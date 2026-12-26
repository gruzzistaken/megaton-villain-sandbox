/* MegaLoader: what a mod can use.
 *
 * A mod is a 32-bit DLL in the game's Mods folder that exports:
 *     __declspec(dllexport) int mod_start(const MegaApi *api);
 * Return 1 if the mod started, 0 if it can't run. */
#ifndef MEGALOADER_H
#define MEGALOADER_H
#define MEGA_API_VERSION 6

enum { VR_UP = 1, VR_DOWN = 2, VR_LEFT = 4, VR_RIGHT = 8,      /* either stick */
       VR_TRIGGER = 16, VR_UPPER = 32, VR_LOWER = 64,         /* upper is B or Y, lower is A or X */
       VR_BOTH_STICKS = 128, VR_OTHER = 256 };                /* both sticks pressed in at once */

enum { TOP_LEFT, TOP_RIGHT, BOTTOM_LEFT, BOTTOM_RIGHT, MIDDLE, RIGHT_SIDE };       /* the last one is halfway up, since version 6 */

typedef struct MegaApi {
    int version;
    /* Adds a line to Mods\loader_log.txt. */
    void (*log)(const char *format, ...);
    /* Calls the function once per keyboard read, on the game's own thread. */
    void (*on_frame)(void (*function)(void));
    /* Keys are DirectInput numbers (DIK_...), so Num Lock doesn't matter. */
    int (*key_held)(int key);
    int (*key_pressed)(int key);      /* true once per press */
    /* While on, the game itself sees no keyboard at all (for typing). */
    void (*block_game_keys)(int on);
    /* Text that stays up until changed. NULL or "" removes it. Lines end in \n. */
    void (*show_text)(const char *text);
    /* Version 2. While on, the game does not see this one key; mods still do. */
    void (*hide_key)(int key, int on);
    /* Version 3. Whites out the whole screen: 0 is not at all, 1 is completely. Stays until changed. */
    void (*flash)(float amount);
    /* Version 4. The buttons held on the VR controllers, left and right together: VR_... below. 0 without a headset. */
    unsigned (*vr_buttons)(void);
    /* While on, the game sees no buttons or sticks on the VR controllers. Text always shows in the headset too. */
    void (*block_vr)(int on);
    /* Version 5. A picture in a corner or the middle of the screen, and of the view in a headset, that stays until changed. It's copied.
     * Pixels are 0xAARRGGBB, rows from the top, with the colors already multiplied by the alpha. Size is its height as a part
     * of the screen's height. NULL pixels remove it. */
    void (*show_picture)(int corner, const unsigned *pixels, int width, int height, float size);
} MegaApi;
#endif
