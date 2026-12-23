// Nintendo Switch renderer choice, by the settings file's `renderer`:
//   0  OpenGL on Mesa (backend_gl.cpp): drawn by the GPU at the output resolution (720p or 1080p)
//   1  the SDK's CPU reference renderer (platform/linux/backend_sw.cpp): the console's 640x480, slow
// When OpenGL cannot start, the software renderer takes over, so the game still runs.
#include <memory>

#include "app/app.h"
#include "core/log.h"
#include "gpu/backend.h"

namespace app {
// app_switch.cpp: the display follows the renderer (an EGL window surface or the libnx framebuffer)
void UseSoftwareDisplay();
}

namespace gpu {

std::unique_ptr<Backend> CreateSoftwareBackend();
#if TCNYC_SWITCH_GL
std::unique_ptr<Backend> CreateGlBackend();
#endif

namespace {

// the backend picked at Init, when the back buffer's size is known; every call goes to it
class Chosen final : public Backend {
public:
    bool Init(uint32_t width, uint32_t height) override {
#if TCNYC_SWITCH_GL
        if (app::Snapshot().renderer == 0) {
            auto gl = CreateGlBackend();
            if (gl->Init(width, height)) {
                LOGR("renderer: OpenGL (Mesa)");
                inner_ = std::move(gl);
                return true;
            }
            LOGE("renderer: OpenGL could not start, using the software renderer");
        }
#endif
        app::UseSoftwareDisplay();
        LOGR("renderer: reference software renderer (Switch)");
        inner_ = CreateSoftwareBackend();
        return inner_->Init(width, height);
    }
    void Clear(const State& s, uint32_t count, const uint8_t* rects, uint32_t flags, uint32_t color, float z,
               uint32_t stencil) override {
        inner_->Clear(s, count, rects, flags, color, z, stencil);
    }
    void Draw(const State& s, uint32_t prim, uint32_t start, uint32_t count, const uint8_t* indices) override {
        inner_->Draw(s, prim, start, count, indices);
    }
    void Copy(const Surface& src, const Surface& dst, uint32_t count, uint32_t rects, uint32_t points) override {
        inner_->Copy(src, dst, count, rects, points);
    }
    void Present(const Surface& front) override { inner_->Present(front); }
    void InvalidateMemory(uint32_t va, uint32_t size) override { inner_->InvalidateMemory(va, size); }
    void Sync(uint32_t data, uint32_t size) override { inner_->Sync(data, size); }
    void SyncLate(uint32_t data) override { inner_->SyncLate(data); }
    bool DeliverLate(uint32_t data) override { return inner_->DeliverLate(data); }
    void RecordLate(uint32_t data) override { inner_->RecordLate(data); }
    void Flush() override { inner_->Flush(); }
    void SetGamma(const uint8_t* ramp) override { inner_->SetGamma(ramp); }
    bool ClearPicturesInGuestMemory() const override { return inner_ && inner_->ClearPicturesInGuestMemory(); }
    bool PicturesAtSurfaceBase() const override { return inner_ && inner_->PicturesAtSurfaceBase(); }
    void ClearReport() override { inner_->ClearReport(); }
    void GetReport(uint32_t report) override { inner_->GetReport(report); }

private:
    std::unique_ptr<Backend> inner_;
};

}  // namespace

std::unique_ptr<Backend> CreateBackend() { return std::make_unique<Chosen>(); }

}  // namespace gpu
