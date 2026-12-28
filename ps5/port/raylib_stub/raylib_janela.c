// What the runtime's own window and audio device would call. The game's
// front end stands in for both, so no window is ever ready and no device
// ever open: raylib's own answers before InitWindow and InitAudioDevice.
#include "raylib.h"

void SetConfigFlags(unsigned int flags) { (void)flags; }
void InitWindow(int width, int height, const char *title) { (void)width; (void)height; (void)title; }
void CloseWindow(void) {}
bool WindowShouldClose(void) { return true; }
bool IsWindowReady(void) { return false; }
void SetTargetFPS(int fps) { (void)fps; }
void SetExitKey(int key) { (void)key; }
int GetScreenWidth(void) { return 0; }
int GetScreenHeight(void) { return 0; }
void BeginDrawing(void) {}
void EndDrawing(void) {}
void ClearBackground(Color color) { (void)color; }
void DrawTexturePro(Texture2D t, Rectangle s, Rectangle d, Vector2 o, float r, Color c)
{ (void)t; (void)s; (void)d; (void)o; (void)r; (void)c; }
void DrawTexture(Texture2D t, int x, int y, Color c) { (void)t; (void)x; (void)y; (void)c; }
void DrawText(const char *s, int x, int y, int z, Color c) { (void)s; (void)x; (void)y; (void)z; (void)c; }
Image GenImageColor(int w, int h, Color c) { (void)w; (void)h; (void)c; return (Image){0}; }
Image LoadImageFromTexture(Texture2D t) { (void)t; return (Image){0}; }
Texture2D LoadTextureFromImage(Image i) { (void)i; return (Texture2D){0}; }
void UpdateTexture(Texture2D t, const void *p) { (void)t; (void)p; }
void UnloadTexture(Texture2D t) { (void)t; }
void UnloadImage(Image i) { (void)i; }
bool ExportImage(Image i, const char *f) { (void)i; (void)f; return false; }
void SetTextureFilter(Texture2D t, int f) { (void)t; (void)f; }
bool IsGamepadAvailable(int g) { (void)g; return false; }
bool IsGamepadButtonDown(int g, int b) { (void)g; (void)b; return false; }
float GetGamepadAxisMovement(int g, int a) { (void)g; (void)a; return 0.0f; }
bool IsKeyDown(int k) { (void)k; return false; }
bool IsKeyPressed(int k) { (void)k; return false; }
void InitAudioDevice(void) {}
void CloseAudioDevice(void) {}
bool IsAudioDeviceReady(void) { return false; }
Wave LoadWaveFromMemory(const char *t, const unsigned char *d, int n) { (void)t; (void)d; (void)n; return (Wave){0}; }
Sound LoadSoundFromWave(Wave w) { (void)w; return (Sound){0}; }
void UnloadWave(Wave w) { (void)w; }
void UnloadSound(Sound s) { (void)s; }
void PlaySound(Sound s) { (void)s; }
void StopSound(Sound s) { (void)s; }
bool IsSoundPlaying(Sound s) { (void)s; return false; }
void SetSoundPitch(Sound s, float p) { (void)s; (void)p; }
void SetSoundVolume(Sound s, float v) { (void)s; (void)v; }
void ImageCrop(Image *i, Rectangle c) { (void)i; (void)c; }
