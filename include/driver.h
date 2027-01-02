/* Driver interface for NebulaOS */
#ifndef INCLUDE_DRIVER_H
#define INCLUDE_DRIVER_H

#include <stdint.h>

/* What a driver can do. Ask for a capability, not for a device name. */
#define CAP_NETWORK  (1u << 0)
#define CAP_STORAGE  (1u << 1)
#define CAP_AUDIO    (1u << 2)
#define CAP_INPUT    (1u << 3)
#define CAP_DISPLAY  (1u << 4)

typedef struct driver_ops {
    const char *name;
    int (*probe)(uint16_t vendor_id, uint16_t device_id);
    int (*init)(void);
    int (*shutdown)(void);
    int (*read)(void *buf, int len);
    int (*write)(const void *buf, int len);
    uint32_t caps;   /* CAP_* bits */
} driver_ops_t;

/* Register a driver implementation with the kernel driver manager. */
int driver_register(const driver_ops_t *ops);

/* Find a registered driver by name. Returns NULL if not found. */
const driver_ops_t *driver_find_by_name(const char *name);

/* First registered driver that offers every bit in caps, or NULL. */
const driver_ops_t *device_ask(uint32_t caps);

/* Initialize all registered drivers (called during boot or on demand). */
int drivers_init_all(void);

#endif /* INCLUDE_DRIVER_H */
