/* The first MegaLoader mod: a small menu that proves the loader works. */
#include <stdio.h>
#include "megaloader.h"

static const MegaApi *mega;
static int open_menu, presses;

static void draw(void)
{
    char text[256];
    if (!open_menu) { mega->show_text(NULL); return; }
    snprintf(text, sizeof text,
        "MEGALOADER WORKS\n"
        "Keypad 0: open or close this\n"
        "Keypad 8: count presses (%d so far)", presses);
    mega->show_text(text);
}

static void frame(void)
{
    if (mega->key_pressed(0x52)) { open_menu = !open_menu; mega->log("test menu %s", open_menu ? "opened" : "closed"); draw(); }
    if (mega->version >= 3) mega->flash(mega->key_held(0x51) ? 1 : 0);    /* Keypad 3 */
    if (open_menu && mega->key_pressed(0x48)) { presses++; draw(); }
}

__declspec(dllexport) int mod_start(const MegaApi *api)
{
    if (api->version < 1) return 0;
    mega = api;
    open_menu = 1;
    draw();
    mega->on_frame(frame);
    return 1;
}
