#include <nebula/screen.h>
#include <nebula/color.h>

void draw_login()
{
    int width = (int)screen_width();
    int height = (int)screen_height();
    screen_clear(COLOR_DARK_BACKGROUND);
    screen_draw_rect(width / 2 - 200, height / 2 - 150, 400, 300,
                     COLOR_DARK_PANEL);
    screen_draw_rect(width / 2 - 200, height / 2 - 150, 400, 50, COLOR_BLUE);
    screen_draw_text(width / 2 - 70, height / 2 - 130,
                     "NebulaOS Login", COLOR_WHITE);
    screen_draw_rect(width / 2 - 150, height / 2 - 60, 300, 40, COLOR_BLACK);
    screen_draw_text(width / 2 - 135, height / 2 - 45,
                     "Username: admin", COLOR_WHITE);
    screen_draw_rect(width / 2 - 150, height / 2, 300, 40, COLOR_BLACK);
    screen_draw_text(width / 2 - 135, height / 2 + 15,
                     "Password: ********", COLOR_WHITE);
    screen_draw_rect(width / 2 - 75, height / 2 + 75, 150, 40, COLOR_GREEN);
    screen_draw_text(width / 2 - 30, height / 2 + 88, "LOGIN", COLOR_WHITE);
}

void draw_system_monitor()
{
    int width = (int)screen_width();
    screen_clear(COLOR_BLACK);
    screen_draw_rect(0, 0, (nebula_u32)width, 55, COLOR_DARK_PANEL);
    screen_draw_text(20, 18, "NEBULA SYSTEM MONITOR", COLOR_CYAN);
    screen_draw_text(30, 90, "CPU USAGE", COLOR_WHITE);
    screen_draw_rect(30, 120, 400, 25, COLOR_DARK_PANEL);
    screen_draw_rect(30, 120, 280, 25, COLOR_GREEN);
    screen_draw_text(445, 125, "70%", COLOR_WHITE);
    screen_draw_text(30, 180, "MEMORY USAGE", COLOR_WHITE);
    screen_draw_rect(30, 210, 400, 25, COLOR_DARK_PANEL);
    screen_draw_rect(30, 210, 320, 25, COLOR_BLUE);
    screen_draw_text(445, 215, "80%", COLOR_WHITE);
    screen_draw_text(30, 270, "DISK USAGE", COLOR_WHITE);
    screen_draw_rect(30, 300, 400, 25, COLOR_DARK_PANEL);
    screen_draw_rect(30, 300, 160, 25, COLOR_CYAN);
    screen_draw_text(445, 305, "40%", COLOR_WHITE);
    screen_draw_text(30, 370, "NebulaOS x64", COLOR_GRAY);
}

void draw_dashboard()
{
    int width = (int)screen_width();
    int height = (int)screen_height();
    screen_clear(COLOR_DARK_BACKGROUND);
    screen_draw_rect(0, 0, 200, (nebula_u32)height, COLOR_DARK_PANEL);
    screen_draw_text(25, 30, "NEBULA", COLOR_CYAN);
    screen_draw_text(25, 100, "Dashboard", COLOR_WHITE);
    screen_draw_text(25, 145, "Applications", COLOR_GRAY);
    screen_draw_text(25, 190, "Settings", COLOR_GRAY);
    screen_draw_text(25, 235, "About", COLOR_GRAY);
    screen_draw_rect(200, 0, (nebula_u32)(width - 200), 65, COLOR_DARK_PANEL);
    screen_draw_text(230, 25, "Welcome to NebulaOS", COLOR_WHITE);
    screen_draw_rect(230, 100, 220, 130, COLOR_DARK_PANEL);
    screen_draw_text(250, 120, "Applications", COLOR_CYAN);
    screen_draw_text(250, 165, "12 Installed", COLOR_WHITE);
    screen_draw_rect(480, 100, 220, 130, COLOR_DARK_PANEL);
    screen_draw_text(500, 120, "Memory", COLOR_CYAN);
    screen_draw_text(500, 165, "4 GB RAM", COLOR_WHITE);
    screen_draw_rect(730, 100, 220, 130, COLOR_DARK_PANEL);
    screen_draw_text(750, 120, "System", COLOR_CYAN);
    screen_draw_text(750, 165, "Running", COLOR_GREEN);
    screen_draw_rect(230, height - 100, (nebula_u32)(width - 260), 65,
                     COLOR_DARK_PANEL);
    screen_draw_text(250, height - 75, "System Status: Operational",
                     COLOR_GREEN);
}
