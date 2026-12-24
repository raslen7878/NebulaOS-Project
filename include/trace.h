/* Temporary debug trace -> serial. Set NEBULA_TRACE to 0 (or delete the TRACE lines) when done. */
#ifndef NEBULA_TRACE_H
#define NEBULA_TRACE_H
#define NEBULA_TRACE 0
#include "serial.h"
#ifndef NEBULA_TRACE
#define NEBULA_TRACE 1
#endif
#if NEBULA_TRACE
#define TRACE(s)      serial_write(s)
#define TRACE_D(s, v) do { serial_write(s); serial_write_dec((uint32_t)(v)); serial_write("\n"); } while (0)
#define TRACE_H(s, v) do { serial_write(s); serial_write_hex((uint32_t)(v)); serial_write("\n"); } while (0)
#else
#define TRACE(s)      ((void)0)
#define TRACE_D(s, v) ((void)0)
#define TRACE_H(s, v) ((void)0)
#endif
#endif
