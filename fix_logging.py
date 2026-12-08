#!/usr/bin/env python3
"""Make logging_vlog() format its message (printf style) instead of logging the raw format string.
Run from the NebulaOS folder:  python3 fix_logging.py        (backup: core/logging.c.bak)"""
import shutil, sys

path = sys.argv[1] if len(sys.argv) > 1 else 'core/logging.c'
text = open(path, encoding='utf-8').read()

old_include = '#include <stdio.h>\n'
old_func = '''void logging_vlog(int level, int facility, const char *format, ...)
{
    /* For now, just log the format string without formatting */
    logging_log(level, facility, format);
}'''
new_func = '''int vsnprintf(char *str, size_t size, const char *format, va_list args);

void logging_vlog(int level, int facility, const char *format, ...)
{
    char message[256];
    va_list args;

    va_start(args, format);
    vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    logging_log(level, facility, message);
}'''

if 'va_start' in text:
    sys.exit('Already fixed.')
for what, old in (('#include <stdio.h>', old_include), ('logging_vlog body', old_func)):
    n = text.count(old)
    if n != 1:
        sys.exit(f'ABORT: "{what}" found {n} times (expected 1). Nothing was changed.')

text = text.replace(old_include, old_include + '#include <stdarg.h>\n')
text = text.replace(old_func, new_func)
shutil.copy(path, path + '.bak')
open(path, 'w', encoding='utf-8').write(text)
print('OK: logging_vlog now formats its arguments (backup:', path + '.bak)')
