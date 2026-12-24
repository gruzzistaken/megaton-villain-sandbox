/* MegaLoader: what a mod can use.
 *
 * A mod is a 32-bit DLL in the game's Mods folder that exports:
 *     __declspec(dllexport) int mod_start(const MegaApi *api);
 * Return 1 if the mod started, 0 if it can't run. */
#ifndef MEGALOADER_H
#define MEGALOADER_H
#define MEGA_API_VERSION 4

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
    /* Version 4. A purple arrow. Its tip is at x, y (0 to 1 from the left and from the top of the screen), it points
     * turn radians clockwise from right, and it's size of the screen's height long. Size 0 removes it. */
    void (*show_arrow)(float x, float y, float turn, float size);
} MegaApi;
#endif
