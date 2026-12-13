#include "SdlRenderer.h"

#include "imgui.h"
#include <SDL3/SDL.h>
#include "stb_image.h"

#include <vector>

namespace {
SDL_Renderer*          g_renderer = nullptr;
std::vector<SDL_FColor> g_colors;   // ImGui packs colours as ABGR bytes, SDL_RenderGeometryRaw wants floats

void UpdateTexture(ImTextureData* tex) {
    switch (tex->Status) {
    case ImTextureStatus_WantCreate: {
        SDL_Texture* t = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, tex->Width, tex->Height);
        if (!t) { SDL_Log("Hub: cannot create font texture: %s", SDL_GetError()); return; }
        SDL_UpdateTexture(t, nullptr, tex->GetPixels(), tex->GetPitch());
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);   // glyphs are baked at the display's pixel density: sampling must not blur them
        tex->SetTexID(static_cast<ImTextureID>(reinterpret_cast<intptr_t>(t)));
        tex->SetStatus(ImTextureStatus_OK);
        break;
    }
    case ImTextureStatus_WantUpdates: {
        SDL_Texture* t = reinterpret_cast<SDL_Texture*>(static_cast<intptr_t>(tex->GetTexID()));
        const ImTextureRect& r = tex->UpdateRect;
        SDL_Rect rect = { r.x, r.y, r.w, r.h };
        SDL_UpdateTexture(t, &rect, tex->GetPixelsAt(r.x, r.y), tex->GetPitch());
        tex->SetStatus(ImTextureStatus_OK);
        break;
    }
    case ImTextureStatus_WantDestroy:
        if (tex->UnusedFrames > 0) {
            SDL_DestroyTexture(reinterpret_cast<SDL_Texture*>(static_cast<intptr_t>(tex->GetTexID())));
            tex->SetTexID(ImTextureID_Invalid);
            tex->SetStatus(ImTextureStatus_Destroyed);
        }
        break;
    default: break;
    }
}
} // namespace

namespace HubGfx {

bool Init(SDL_Renderer* renderer) {
    g_renderer = renderer;
    ImGuiIO& io = ImGui::GetIO();
    io.BackendRendererName = "sage_hub_sdl_renderer";
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
    return true;
}

void Shutdown() {
    for (ImTextureData* tex : ImGui::GetPlatformIO().Textures) {
        if (tex->RefCount == 1 && tex->Status != ImTextureStatus_Destroyed && tex->GetTexID() != ImTextureID_Invalid) {
            SDL_DestroyTexture(reinterpret_cast<SDL_Texture*>(static_cast<intptr_t>(tex->GetTexID())));
            tex->SetTexID(ImTextureID_Invalid);
            tex->SetStatus(ImTextureStatus_Destroyed);
        }
    }
    g_renderer = nullptr;
}

void Render(ImDrawData* dd) {
    if (!g_renderer || !dd) return;

    if (dd->Textures)
        for (ImTextureData* tex : *dd->Textures)
            if (tex->Status != ImTextureStatus_OK) UpdateTexture(tex);

    // ImGui works in points; SDL_Renderer works in pixels. One render scale covers retina displays.
    const float sx = dd->FramebufferScale.x, sy = dd->FramebufferScale.y;
    if (dd->DisplaySize.x <= 0 || dd->DisplaySize.y <= 0) return;

    float oldSx = 1, oldSy = 1;
    SDL_GetRenderScale(g_renderer, &oldSx, &oldSy);
    SDL_SetRenderScale(g_renderer, sx, sy);
    SDL_Rect oldClip{}; const bool hadClip = SDL_RenderClipEnabled(g_renderer);
    if (hadClip) SDL_GetRenderClipRect(g_renderer, &oldClip);

    for (const ImDrawList* list : dd->CmdLists) {
        const ImDrawVert* vtx = list->VtxBuffer.Data;
        const ImDrawIdx*  idx = list->IdxBuffer.Data;

        g_colors.resize(list->VtxBuffer.Size);
        for (int i = 0; i < list->VtxBuffer.Size; ++i) {
            const ImU32 c = vtx[i].col;
            g_colors[i] = { float(c & 0xFF) / 255.0f, float((c >> 8) & 0xFF) / 255.0f, float((c >> 16) & 0xFF) / 255.0f, float(c >> 24) / 255.0f };
        }

        for (const ImDrawCmd& cmd : list->CmdBuffer) {
            if (cmd.UserCallback) {
                if (cmd.UserCallback != ImDrawCallback_ResetRenderState) cmd.UserCallback(list, &cmd);
                continue;
            }
            // clip rect in points -> SDL_Rect in the scaled space
            const ImVec2 clipMin(cmd.ClipRect.x - dd->DisplayPos.x, cmd.ClipRect.y - dd->DisplayPos.y);
            const ImVec2 clipMax(cmd.ClipRect.z - dd->DisplayPos.x, cmd.ClipRect.w - dd->DisplayPos.y);
            if (clipMax.x <= clipMin.x || clipMax.y <= clipMin.y) continue;
            SDL_Rect clip = { int(clipMin.x), int(clipMin.y), int(clipMax.x - clipMin.x + 0.999f), int(clipMax.y - clipMin.y + 0.999f) };
            SDL_SetRenderClipRect(g_renderer, &clip);

            SDL_Texture* tex = reinterpret_cast<SDL_Texture*>(static_cast<intptr_t>(cmd.GetTexID()));
            const ImDrawVert* v = vtx + cmd.VtxOffset;
            const SDL_FColor* c = g_colors.data() + cmd.VtxOffset;
            SDL_RenderGeometryRaw(g_renderer, tex,
                reinterpret_cast<const float*>(reinterpret_cast<const char*>(v) + offsetof(ImDrawVert, pos)), sizeof(ImDrawVert),
                c, sizeof(SDL_FColor),
                reinterpret_cast<const float*>(reinterpret_cast<const char*>(v) + offsetof(ImDrawVert, uv)), sizeof(ImDrawVert),
                list->VtxBuffer.Size - cmd.VtxOffset,
                idx + cmd.IdxOffset, int(cmd.ElemCount), sizeof(ImDrawIdx));
        }
    }

    if (hadClip) SDL_SetRenderClipRect(g_renderer, &oldClip); else SDL_SetRenderClipRect(g_renderer, nullptr);
    SDL_SetRenderScale(g_renderer, oldSx, oldSy);
}

SDL_Texture* LoadTexture(SDL_Renderer* renderer, const char* path, int* w, int* h) {
    int iw = 0, ih = 0, comp = 0;
    unsigned char* pixels = stbi_load(path, &iw, &ih, &comp, 4);
    if (!pixels) return nullptr;
    SDL_Texture* t = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STATIC, iw, ih);
    if (t) {
        SDL_UpdateTexture(t, nullptr, pixels, iw * 4);
        SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        SDL_SetTextureScaleMode(t, SDL_SCALEMODE_NEAREST);
        if (w) *w = iw;
        if (h) *h = ih;
    }
    stbi_image_free(pixels);
    return t;
}

} // namespace HubGfx
