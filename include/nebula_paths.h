/* NebulaOS standard filesystem layout. Use these names instead of
 * writing paths by hand. */
#pragma once

/* System resources */
#define NEBULA_SYSTEM_DIR       "/system"
#define NEBULA_ICONS_DIR        "/system/icons"
#define NEBULA_APP_ICONS_DIR    "/system/icons/apps"
#define NEBULA_FONTS_DIR        "/system/fonts"
#define NEBULA_WALLPAPERS_DIR   "/system/wallpapers"
#define NEBULA_THEMES_DIR       "/system/themes"

/* Installed applications */
#define NEBULA_APPS_DIR         "/apps"

/* Configuration */
#define NEBULA_ETC_DIR          "/etc"
#define NEBULA_SYSCONFIG_DIR    "/etc/nebula"

/* Variable data */
#define NEBULA_VAR_DIR          "/var"
#define NEBULA_LOG_DIR          "/var/log"
#define NEBULA_CACHE_DIR        "/var/cache"
#define NEBULA_TMP_DIR          "/tmp"

/* User (hidden folders start with a dot) */
#define NEBULA_HOME_DIR         "/home"
#define NEBULA_USER_CONFIG_DIR  "/home/.config"
#define NEBULA_APP_DATA_DIR     "/home/.appdata"

/* Every directory above; parents come before their children. */
#define NEBULA_SYSTEM_DIRS \
    NEBULA_SYSTEM_DIR, NEBULA_ICONS_DIR, NEBULA_APP_ICONS_DIR, \
    NEBULA_FONTS_DIR, NEBULA_WALLPAPERS_DIR, NEBULA_THEMES_DIR, \
    NEBULA_APPS_DIR, NEBULA_ETC_DIR, NEBULA_SYSCONFIG_DIR, \
    NEBULA_VAR_DIR, NEBULA_LOG_DIR, NEBULA_CACHE_DIR, NEBULA_TMP_DIR, \
    NEBULA_HOME_DIR, NEBULA_USER_CONFIG_DIR, NEBULA_APP_DATA_DIR
