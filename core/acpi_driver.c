#include "acpi_driver.h"
#include "logging.h"
#include "system.h"
#include "io.h"
#include "serial.h"
#include "paging.h"

/* ============================================================
   Real ACPI: find the tables and power the machine off (S5)

   Needs only what every PC has: the RSDP, the RSDT, the FADT and the _S5_
   object in the DSDT.  Machines whose PM1 control register is not in I/O
   space ("hardware reduced" ACPI) are not handled; acpi_poweroff() then
   returns -1 and the caller falls back to the emulator ports / a message.
   ============================================================ */
typedef struct __attribute__((packed)) {
    char     sig[8];            /* "RSD PTR " */
    uint8_t  checksum;          /* first 20 bytes */
    char     oem[6];
    uint8_t  revision;
    uint32_t rsdt;              /* 32-bit physical address of the RSDT */
} acpi_rsdp_t;

typedef struct __attribute__((packed)) {
    char     sig[4];
    uint32_t length;
    uint8_t  revision;
    uint8_t  checksum;
    char     oem[6];
    char     oem_table[8];
    uint32_t oem_rev;
    uint32_t creator;
    uint32_t creator_rev;
} acpi_sdt_t;

/* FADT byte offsets (ACPI spec, table 5.9) */
#define FADT_DSDT          40
#define FADT_SMI_CMD       48
#define FADT_ACPI_ENABLE   52
#define FADT_PM1A_CNT      64
#define FADT_PM1B_CNT      68
#define FADT_MIN_LEN       72
#define PM1_SCI_EN         (1u << 0)
#define PM1_SLP_EN         (1u << 13)
#define ACPI_MAX_TABLE     (4u * 1024u * 1024u)   /* anything bigger is not a table */

static struct {
    int      parsed;            /* acpi_find_tables() ran */
    int      ok;                /* and found everything needed to power off */
    uintptr_t rsdp, fadt, dsdt;
    uint32_t smi_cmd;
    uint8_t  acpi_enable;
    uint16_t pm1a_cnt, pm1b_cnt;
    uint16_t slp_typa, slp_typb;    /* already shifted to bits 10..12 */
} g_hw;

static uint8_t  rd8(uintptr_t a)  { return *(volatile const uint8_t  *)a; }
static uint32_t rd32(uintptr_t a) { return *(volatile const uint32_t *)a; }

static int sig_is(uintptr_t a, const char *sig, int n)
{
    int i;
    for (i = 0; i < n; i++)
        if ((char)rd8(a + (uint32_t)i) != sig[i])
            return 0;
    return 1;
}

static int sum_ok(uintptr_t a, uint32_t len)
{
    uint8_t sum = 0;
    uint32_t i;
    for (i = 0; i < len; i++)
        sum = (uint8_t)(sum + rd8(a + i));
    return sum == 0;
}

/* RSDP: 16-byte aligned, in the first KB of the EBDA or in 0xE0000..0xFFFFF */
static uintptr_t acpi_find_rsdp_in(uintptr_t start, uintptr_t end)
{
    uintptr_t a;
    for (a = start & ~15u; a + 20u <= end; a += 16u)
        if (sig_is(a, "RSD PTR ", 8) && sum_ok(a, 20u))
            return a;
    return 0;
}

static uintptr_t acpi_find_rsdp(void)
{
    /* BIOS data area word 0x40E = EBDA segment.  The address is passed through an
       asm statement so the compiler does not treat it as a NULL-page access. */
    uintptr_t bda = 0x40Eu, ebda;
    uintptr_t r = 0;

    __asm__ volatile("" : "+r"(bda));
    ebda = (uintptr_t)(*(volatile const uint16_t *)bda) << 4;
    if (ebda >= 0x80000u && ebda < 0xA0000u)
        r = acpi_find_rsdp_in(ebda, ebda + 1024u);
    if (!r)
        r = acpi_find_rsdp_in(0xE0000u, 0x100000u);      /* where nearly every BIOS puts it */
    return r;
}

/* Looks for the \_S5 object in the AML of the DSDT and returns its two SLP_TYP
   values.  AML:  08 _S5_ 12 <PkgLength> <NumElements> <SLP_TYPa> <SLP_TYPb> ...
   An element is 0 (ZeroOp), 1 (OneOp), 0A xx (byte) or 0B xx xx (word). */
static const uint8_t *aml_int(const uint8_t *p, const uint8_t *end, uint16_t *out)
{
    if (p >= end)
        return 0;
    if (*p == 0x0A && p + 1 < end) { *out = p[1];                                 return p + 2; }
    if (*p == 0x0B && p + 2 < end) { *out = (uint16_t)(p[1] | (p[2] << 8));       return p + 3; }
    if (*p == 0x00 || *p == 0x01)  { *out = *p;                                   return p + 1; }
    if (*p < 0x40)                 { *out = *p;                                   return p + 1; }   /* bare byte */
    return 0;
}

int acpi_find_s5(const uint8_t *aml, uint32_t len, uint16_t *typa, uint16_t *typb)
{
    const uint8_t *end = aml + len, *p;

    if (!aml || len < 10u)
        return -1;
    for (p = aml + 2; p + 5 < end; p++) {
        uint8_t lead;
        uint16_t a, b;
        const uint8_t *q;

        if (p[0] != '_' || p[1] != 'S' || p[2] != '5' || p[3] != '_' || p[4] != 0x12)
            continue;
        /* it must be a Name: 08 _S5_  or  08 5C _S5_ */
        if (!(p[-1] == 0x08 || (p[-1] == 0x5C && p[-2] == 0x08)))
            continue;
        q = p + 5;
        if (q >= end)
            return -1;
        lead = *q;
        q += ((lead >> 6) & 3u) + 1u;          /* PkgLength: 1..4 bytes */
        q += 1;                                 /* NumElements */
        q = aml_int(q, end, &a);
        if (!q)
            return -1;
        q = aml_int(q, end, &b);
        if (!q)
            return -1;
        *typa = (uint16_t)((a & 7u) << 10);
        *typb = (uint16_t)((b & 7u) << 10);
        return 0;
    }
    return -1;
}

/* Parses the tables once.  0 = everything needed for a power off was found. */
int acpi_find_tables(void)
{
    uintptr_t rsdt;
    uint32_t n, i, len;

    if (g_hw.parsed)
        return g_hw.ok ? 0 : -1;
    g_hw.parsed = 1;

    g_hw.rsdp = acpi_find_rsdp();
    if (!g_hw.rsdp) {
        serial_write("[acpi] no RSDP found\n");
        return -1;
    }
    rsdt = ((const acpi_rsdp_t *)g_hw.rsdp)->rsdt;
    len = rsdt ? rd32(rsdt + 4) : 0;
    if (!rsdt || !sig_is(rsdt, "RSDT", 4) || len < sizeof(acpi_sdt_t) ||
        len > ACPI_MAX_TABLE || !sum_ok(rsdt, len)) {
        serial_write("[acpi] RSDT missing or corrupt\n");
        return -1;
    }
    n = (len - (uint32_t)sizeof(acpi_sdt_t)) / 4u;
    for (i = 0; i < n; i++) {
        uint32_t t = rd32(rsdt + (uint32_t)sizeof(acpi_sdt_t) + i * 4u);
        if (t && sig_is(t, "FACP", 4)) {
            uint32_t l = rd32(t + 4);
            if (l >= FADT_MIN_LEN && l <= ACPI_MAX_TABLE && sum_ok(t, l)) {
                g_hw.fadt = t;
                break;
            }
        }
    }
    if (!g_hw.fadt) {
        serial_write("[acpi] FADT not found\n");
        return -1;
    }
    g_hw.dsdt        = rd32(g_hw.fadt + FADT_DSDT);
    g_hw.smi_cmd     = rd32(g_hw.fadt + FADT_SMI_CMD);
    g_hw.acpi_enable = rd8 (g_hw.fadt + FADT_ACPI_ENABLE);
    g_hw.pm1a_cnt    = (uint16_t)rd32(g_hw.fadt + FADT_PM1A_CNT);
    g_hw.pm1b_cnt    = (uint16_t)rd32(g_hw.fadt + FADT_PM1B_CNT);
    if (!g_hw.pm1a_cnt) {
        serial_write("[acpi] PM1a control block is not in I/O space: cannot power off\n");
        return -1;
    }

    len = g_hw.dsdt ? rd32(g_hw.dsdt + 4) : 0;
    if (!g_hw.dsdt || !sig_is(g_hw.dsdt, "DSDT", 4) || len < sizeof(acpi_sdt_t) ||
        len > ACPI_MAX_TABLE || !sum_ok(g_hw.dsdt, len)) {
        serial_write("[acpi] DSDT missing or corrupt\n");
        return -1;
    }
    if (acpi_find_s5((const uint8_t *)g_hw.dsdt + sizeof(acpi_sdt_t),
                     len - (uint32_t)sizeof(acpi_sdt_t), &g_hw.slp_typa, &g_hw.slp_typb) < 0) {
        serial_write("[acpi] _S5_ not found in the DSDT\n");
        return -1;
    }
    g_hw.ok = 1;
    return 0;
}

/* Powers the machine off.  Returns only when it did not work (-1). */
int acpi_poweroff(void)
{
    uint32_t i;

    __asm__ volatile("cli");
    paging_switch(0);                       /* kernel address space: the tables may sit in the user window */
    if (acpi_find_tables() < 0)
        return -1;

    /* ACPI mode: the firmware may still own the power registers */
    if (!(inw(g_hw.pm1a_cnt) & PM1_SCI_EN) && g_hw.smi_cmd && g_hw.acpi_enable) {
        outb(g_hw.acpi_enable, (uint16_t)g_hw.smi_cmd);
        for (i = 0; i < 3000000u && !(inw(g_hw.pm1a_cnt) & PM1_SCI_EN); i++)
            outb(0, 0x80);                  /* ~1 us per I/O delay */
    }
    serial_write("[acpi] entering S5\n");
    outw((uint16_t)(g_hw.slp_typa | PM1_SLP_EN), g_hw.pm1a_cnt);
    if (g_hw.pm1b_cnt)
        outw((uint16_t)(g_hw.slp_typb | PM1_SLP_EN), g_hw.pm1b_cnt);
    for (i = 0; i < 3000000u; i++)          /* give the hardware time to cut the power */
        outb(0, 0x80);
    serial_write("[acpi] S5 write did not power off\n");
    return -1;
}

/* what acpi_find_tables() found, for acpi_dump_info() and the tests */
int acpi_poweroff_ready(void)
{
    return acpi_find_tables() == 0;
}


/* Global ACPI system info */
static acpi_info_t g_acpi = {0};
static acpi_power_profile_t g_acpi_profile = ACPI_PROFILE_BALANCED;
static acpi_system_state_t g_acpi_system_state = ACPI_SYSTEM_STATE_S0;

/* Initialize ACPI subsystem */
int acpi_init(void)
{
    logging_vlog(LOG_INFO, LOG_KERN, "Initializing ACPI subsystem...");
    
    /* Detect ACPI */
    if (acpi_detect() != 0) {
        logging_vlog(LOG_WARNING, LOG_KERN, "ACPI detection failed!");
        return -1;
    }
    
    g_acpi.acpi_version = 6;  /* ACPI 6.0 */
    g_acpi.num_cpus = 4;
    g_acpi.num_devices = 16;
    
    /* Initialize CPUs */
    for (uint32_t i = 0; i < g_acpi.num_cpus; i++) {
        g_acpi.cpus[i].cpu_id = i;
        g_acpi.cpus[i].online = 1;
        g_acpi.cpus[i].current_pstate = 0;
        g_acpi.cpus[i].current_cstate = 0;
        g_acpi.cpus[i].temperature_celsius = 45;
        g_acpi.cpus[i].power_consumed_mj = 0;
        
        /* P-states (frequency scaling) */
        for (int j = 0; j < 16; j++) {
            g_acpi.cpus[i].pstates[j].frequency_mhz = 500 + (j * 200);
            g_acpi.cpus[i].pstates[j].voltage_mv = 800 + (j * 20);
            g_acpi.cpus[i].pstates[j].power_mw = 100 + (j * 50);
            g_acpi.cpus[i].pstates[j].supported = 1;
        }
        
        /* C-states (idle states) */
        acpi_cstate_t cstates_template[] = {
            {0, 0, 15, 1},      /* C0: Active */
            {1, 1, 8, 1},       /* C1: Halt */
            {2, 10, 4, 1},      /* C2: Stop clock */
            {3, 100, 2, 1},     /* C3: Sleep */
            {4, 1000, 1, 1},    /* C4: Deep sleep */
            {5, 5000, 0.5f, 0}, /* C5: Deeper sleep (optional) */
            {6, 10000, 0.1f, 0} /* C6: Deepest sleep (optional) */
        };
        
        for (int j = 0; j < 7; j++) {
            g_acpi.cpus[i].cstates[j] = cstates_template[j];
        }
    }
    
    /* Initialize devices */
    const char *device_ids[] = {
        "INT3400", "INTC1001", "PNP0A08", "PNP0C0D",
        "PNP0C0E", "PNP0F13", "PNP0303", "ACPI0007",
        "LNXPWRBN", "PNP0C09", "ATK3001", "SYN2B30"
    };
    
    for (uint32_t i = 0; i < 12 && i < ACPI_MAX_DEVICES; i++) {
        for (int j = 0; j < 32 && device_ids[i][j]; j++) {
            g_acpi.devices[i].device_id[j] = device_ids[i][j];
        }
        g_acpi.devices[i].power_state = 0;  /* On */
        g_acpi.devices[i].power_mw = 10 + (i * 5);
        g_acpi.devices[i].can_power_manage = 1;
    }
    
    logging_vlog(LOG_INFO, LOG_KERN, "ACPI initialized: %u CPUs, %u devices", 
               g_acpi.num_cpus, g_acpi.num_devices);
    return 0;
}

/* Detect ACPI: looks for the real tables */
int acpi_detect(void)
{
    logging_vlog(LOG_INFO, LOG_KERN, "Detecting ACPI tables...");

    if (acpi_find_tables() < 0) {
        logging_vlog(LOG_WARNING, LOG_KERN, "ACPI: no usable tables, power off needs the emulator ports");
        return 0;           /* the rest of the driver is a simulation and does not need the tables */
    }
    logging_vlog(LOG_INFO, LOG_KERN, "ACPI: RSDP %x, FADT %x, DSDT %x, PM1a_CNT %x, S5 = %x/%x",
                 g_hw.rsdp, g_hw.fadt, g_hw.dsdt, (uint32_t)g_hw.pm1a_cnt,
                 (uint32_t)g_hw.slp_typa >> 10, (uint32_t)g_hw.slp_typb >> 10);
    return 0;
}

/* Set CPU frequency via P-states */
int acpi_cpu_set_frequency(uint32_t cpu_id, uint32_t frequency_mhz)
{
    if (cpu_id >= g_acpi.num_cpus) {
        return -1;
    }
    
    acpi_cpu_t *cpu = &g_acpi.cpus[cpu_id];
    
    /* Find matching P-state */
    for (int i = 0; i < 16; i++) {
        if (cpu->pstates[i].frequency_mhz == frequency_mhz && cpu->pstates[i].supported) {
            cpu->current_pstate = i;
            logging_vlog(LOG_DEBUG, LOG_KERN, "CPU%u: Set frequency to %u MHz (P%u)", 
                       cpu_id, frequency_mhz, i);
            return 0;
        }
    }
    
    logging_vlog(LOG_WARNING, LOG_KERN, "Frequency %u MHz not supported on CPU%u", 
               frequency_mhz, cpu_id);
    return -1;
}

/* Get current CPU frequency */
uint32_t acpi_cpu_get_frequency(uint32_t cpu_id)
{
    if (cpu_id >= g_acpi.num_cpus) {
        return 0;
    }
    
    acpi_cpu_t *cpu = &g_acpi.cpus[cpu_id];
    uint32_t pstate_idx = cpu->current_pstate;
    return cpu->pstates[pstate_idx].frequency_mhz;
}

/* Set CPU C-state (idle state) */
int acpi_cpu_set_cstate(uint32_t cpu_id, uint8_t cstate)
{
    if (cpu_id >= g_acpi.num_cpus || cstate >= 8) {
        return -1;
    }
    
    acpi_cpu_t *cpu = &g_acpi.cpus[cpu_id];
    
    if (!cpu->cstates[cstate].supported) {
        logging_vlog(LOG_WARNING, LOG_KERN, "C%u not supported on CPU%u", cstate, cpu_id);
        return -1;
    }
    
    cpu->current_cstate = cstate;
    logging_vlog(LOG_DEBUG, LOG_KERN, "CPU%u: Entered C%u (Power: %u mW)", 
               cpu_id, cstate, (uint32_t)cpu->cstates[cstate].power_mw);
    return 0;
}

/* Get current CPU C-state */
uint8_t acpi_cpu_get_cstate(uint32_t cpu_id)
{
    if (cpu_id >= g_acpi.num_cpus) {
        return 0;
    }
    
    return g_acpi.cpus[cpu_id].current_cstate;
}

/* Get CPU temperature */
uint32_t acpi_cpu_get_temperature(uint32_t cpu_id)
{
    if (cpu_id >= g_acpi.num_cpus) {
        return 0;
    }
    
    /* Simulate temperature based on current frequency */
    acpi_cpu_t *cpu = &g_acpi.cpus[cpu_id];
    uint32_t freq = cpu->pstates[cpu->current_pstate].frequency_mhz;
    
    /* Temperature = Base + Frequency/100 */
    uint32_t temp = 30 + (freq / 200);
    cpu->temperature_celsius = temp;
    
    return temp;
}

/* Get total power consumed by CPU */
uint64_t acpi_cpu_get_power_consumed(uint32_t cpu_id)
{
    if (cpu_id >= g_acpi.num_cpus) {
        return 0;
    }
    
    return g_acpi.cpus[cpu_id].power_consumed_mj;
}

/* Enable device */
int acpi_device_enable(const char *device_id)
{
    for (uint32_t i = 0; i < g_acpi.num_devices; i++) {
        if (!g_acpi.devices[i].device_id[0]) continue;
        
        int match = 1;
        for (int j = 0; j < 32; j++) {
            if (g_acpi.devices[i].device_id[j] != device_id[j]) {
                match = 0;
                break;
            }
            if (!device_id[j]) break;
        }
        
        if (match) {
            g_acpi.devices[i].power_state = 0;  /* On */
            logging_vlog(LOG_DEBUG, LOG_KERN, "Device %s: ENABLED", device_id);
            return 0;
        }
    }
    
    return -1;
}

/* Disable device */
int acpi_device_disable(const char *device_id)
{
    for (uint32_t i = 0; i < g_acpi.num_devices; i++) {
        if (!g_acpi.devices[i].device_id[0]) continue;
        
        int match = 1;
        for (int j = 0; j < 32; j++) {
            if (g_acpi.devices[i].device_id[j] != device_id[j]) {
                match = 0;
                break;
            }
            if (!device_id[j]) break;
        }
        
        if (match) {
            g_acpi.devices[i].power_state = 3;  /* Off */
            logging_vlog(LOG_DEBUG, LOG_KERN, "Device %s: DISABLED", device_id);
            return 0;
        }
    }
    
    return -1;
}

/* Set device to standby */
int acpi_device_standby(const char *device_id)
{
    for (uint32_t i = 0; i < g_acpi.num_devices; i++) {
        if (!g_acpi.devices[i].device_id[0]) continue;
        
        int match = 1;
        for (int j = 0; j < 32; j++) {
            if (g_acpi.devices[i].device_id[j] != device_id[j]) {
                match = 0;
                break;
            }
            if (!device_id[j]) break;
        }
        
        if (match) {
            g_acpi.devices[i].power_state = 1;  /* Standby */
            logging_vlog(LOG_DEBUG, LOG_KERN, "Device %s: STANDBY", device_id);
            return 0;
        }
    }
    
    return -1;
}

/* Set device power state */
int acpi_device_set_power_state(const char *device_id, uint8_t state)
{
    for (uint32_t i = 0; i < g_acpi.num_devices; i++) {
        if (!g_acpi.devices[i].device_id[0]) continue;
        
        int match = 1;
        for (int j = 0; j < 32; j++) {
            if (g_acpi.devices[i].device_id[j] != device_id[j]) {
                match = 0;
                break;
            }
            if (!device_id[j]) break;
        }
        
        if (match) {
            g_acpi.devices[i].power_state = state;
            const char *state_str[] = {"On", "Standby", "Sleep", "Off"};
            logging_vlog(LOG_DEBUG, LOG_KERN, "Device %s: %s", 
                       device_id, state_str[state & 3]);
            return 0;
        }
    }
    
    return -1;
}

/* Get device power state */
uint8_t acpi_device_get_power_state(const char *device_id)
{
    for (uint32_t i = 0; i < g_acpi.num_devices; i++) {
        if (!g_acpi.devices[i].device_id[0]) continue;
        
        int match = 1;
        for (int j = 0; j < 32; j++) {
            if (g_acpi.devices[i].device_id[j] != device_id[j]) {
                match = 0;
                break;
            }
            if (!device_id[j]) break;
        }
        
        if (match) {
            return g_acpi.devices[i].power_state;
        }
    }
    
    return 0xFF;
}

/* Set power profile */
int acpi_set_power_profile(acpi_power_profile_t profile)
{
    g_acpi_profile = profile;
    
    const char *profiles[] = {"Performance", "Balanced", "Power Saver", "Custom"};
    logging_vlog(LOG_WARNING, LOG_KERN, "ACPI Power Profile: %s", profiles[profile]);
    
    return 0;
}

/* Get power profile */
acpi_power_profile_t acpi_get_power_profile(void)
{
    return g_acpi_profile;
}

/* Set system power state */
int acpi_set_system_state(acpi_system_state_t state)
{
    g_acpi_system_state = state;
    
    const char *states[] = {"S0 (Normal)", "S1 (Sleep)", "S3 (Suspend)", "S4 (Hibernation)", "S5 (Off)"};
    logging_vlog(LOG_WARNING, LOG_KERN, "Setting system state to %s", states[state]);

    if (state == ACPI_SYSTEM_STATE_S5)
        return acpi_poweroff();             /* does not return when it works */
    return 0;
}

/* Get system power state */
acpi_system_state_t acpi_get_system_state(void)
{
    return g_acpi_system_state;
}

/* Get thermal temperature */
int acpi_thermal_get_temperature(void)
{
    uint32_t temp = 0;
    for (uint32_t i = 0; i < g_acpi.num_cpus; i++) {
        temp += acpi_cpu_get_temperature(i);
    }
    return temp / g_acpi.num_cpus;
}

/* Set thermal limit */
int acpi_thermal_set_limit(uint32_t limit_celsius)
{
    logging_vlog(LOG_INFO, LOG_KERN, "Thermal limit set to %u°C", limit_celsius);
    return 0;
}

/* Enable passive cooling */
int acpi_thermal_enable_passive_cooling(void)
{
    logging_vlog(LOG_INFO, LOG_KERN, "Passive cooling ENABLED");
    return 0;
}

/* Enable active cooling */
int acpi_thermal_enable_active_cooling(void)
{
    logging_vlog(LOG_INFO, LOG_KERN, "Active cooling ENABLED");
    return 0;
}

/* Register event handler (stub) */
int acpi_register_event_handler(uint32_t event_type, acpi_event_callback_t callback)
{
    if (!callback) return -1;
    logging_vlog(LOG_DEBUG, LOG_KERN, "ACPI event handler registered for event 0x%X", event_type);
    return 0;
}

/* Get ACPI info */
acpi_info_t acpi_get_info(void)
{
    return g_acpi;
}

/* Dump ACPI info */
void acpi_dump_info(void)
{
    logging_vlog(LOG_WARNING, LOG_KERN, "========== ACPI SYSTEM INFO ==========");
    logging_vlog(LOG_WARNING, LOG_KERN, "ACPI Version: %u.0", g_acpi.acpi_version);
    logging_vlog(LOG_WARNING, LOG_KERN, "Number of CPUs: %u", g_acpi.num_cpus);
    logging_vlog(LOG_WARNING, LOG_KERN, "Number of Devices: %u", g_acpi.num_devices);
    logging_vlog(LOG_WARNING, LOG_KERN, "Current Power Profile: %u", g_acpi_profile);
    logging_vlog(LOG_WARNING, LOG_KERN, "Current System State: %u", g_acpi_system_state);
    logging_vlog(LOG_WARNING, LOG_KERN, "====================================");
}

/* Dump CPU states */
void acpi_dump_cpu_states(void)
{
    logging_vlog(LOG_WARNING, LOG_KERN, "========== CPU POWER STATES ==========");
    
    for (uint32_t i = 0; i < g_acpi.num_cpus; i++) {
        acpi_cpu_t *cpu = &g_acpi.cpus[i];
        logging_vlog(LOG_WARNING, LOG_KERN, "CPU%u: Online=%u, Freq=%u MHz, Temp=%u°C",
                   i, cpu->online, 
                   cpu->pstates[cpu->current_pstate].frequency_mhz,
                   cpu->temperature_celsius);
    }
    
    logging_vlog(LOG_WARNING, LOG_KERN, "===================================");
}

/* Dump device states */
void acpi_dump_device_states(void)
{
    logging_vlog(LOG_WARNING, LOG_KERN, "========== DEVICE POWER STATES ==========");
    logging_vlog(LOG_WARNING, LOG_KERN, "%-16s %-8s %-10s", "DEVICE", "STATE", "POWER(mW)");
    logging_vlog(LOG_WARNING, LOG_KERN, "----------------------------------------");
    
    const char *state_str[] = {"On", "Standby", "Sleep", "Off"};
    
    for (uint32_t i = 0; i < g_acpi.num_devices; i++) {
        if (g_acpi.devices[i].device_id[0]) {
            logging_vlog(LOG_WARNING, LOG_KERN, "%-16s %-8s %-10u",
                       g_acpi.devices[i].device_id,
                       state_str[g_acpi.devices[i].power_state & 3],
                       g_acpi.devices[i].power_mw);
        }
    }
    
    logging_vlog(LOG_WARNING, LOG_KERN, "========================================");
}
