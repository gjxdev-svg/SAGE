#pragma once

// A small Dear ImGui renderer backend on top of SDL_Renderer. The Hub is a plain 2D window, so it does not need
// the engine's Vulkan / Metal RHI: SDL picks Metal on macOS, Direct3D on Windows and OpenGL on Linux by itself.
// Supports the 1.92+ texture protocol (ImGuiBackendFlags_RendererHasTextures), so fonts are baked on demand.

struct SDL_Renderer;
struct SDL_Texture;
struct ImDrawData;

namespace HubGfx {

bool Init(SDL_Renderer* renderer);
void Shutdown();
void Render(ImDrawData* drawData);

// A texture the Hub owns (the logo). Returns null if the file is missing. Size is in pixels.
SDL_Texture* LoadTexture(SDL_Renderer* renderer, const char* pngPath, int* w, int* h);

} // namespace HubGfx
