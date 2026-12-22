// SPDX-FileCopyrightText: 2026 The MilkDOBS contributors
// SPDX-License-Identifier: GPL-3.0-or-later

#include "milkdobs/engine/InteropPublisher.h"

#include <array>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <utility>

#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

#include "milkdobs/engine/FramePublisher.h"

namespace milkdobs::engine {

namespace {

using Microsoft::WRL::ComPtr;

constexpr GLenum kAccessWriteDiscard = 0x0002; // WGL_ACCESS_WRITE_DISCARD_NV
constexpr GLenum kDeviceLuid = 0x9599;         // GL_DEVICE_LUID_EXT (EXT_external_objects_win32)

struct DxApi {
  HANDLE(WINAPI* openDevice)(void*) = nullptr;
  BOOL(WINAPI* closeDevice)(HANDLE) = nullptr;
  HANDLE(WINAPI* registerObject)(HANDLE, void*, GLuint, GLenum, GLenum) = nullptr;
  BOOL(WINAPI* unregisterObject)(HANDLE, HANDLE) = nullptr;
  BOOL(WINAPI* lockObjects)(HANDLE, GLint, HANDLE*) = nullptr;
  BOOL(WINAPI* unlockObjects)(HANDLE, GLint, HANDLE*) = nullptr;

  bool load() {
    const auto get = [](auto& out, const char* name) {
      out = reinterpret_cast<std::remove_reference_t<decltype(out)>>(wglGetProcAddress(name));
      return out != nullptr;
    };
    return get(openDevice, "wglDXOpenDeviceNV") && get(closeDevice, "wglDXCloseDeviceNV") &&
           get(registerObject, "wglDXRegisterObjectNV") && get(unregisterObject, "wglDXUnregisterObjectNV") &&
           get(lockObjects, "wglDXLockObjectsNV") && get(unlockObjects, "wglDXUnlockObjectsNV");
  }
};

std::string withCode(const char* what, unsigned long code) {
  char text[160];
  std::snprintf(text, sizeof(text), "%s (0x%08lX)", what, code);
  return text;
}

std::int64_t packLuid(const LUID& luid) noexcept {
  std::int64_t packed = 0;
  static_assert(sizeof(packed) == sizeof(luid));
  std::memcpy(&packed, &luid, sizeof(packed));
  return packed;
}

/// The adapter the current GL context runs on, or 0 if the driver does not say.
std::int64_t glAdapterLuid() {
  using GetBytes = void(WINAPI*)(GLenum, GLubyte*);
  const auto getBytes = reinterpret_cast<GetBytes>(wglGetProcAddress("glGetUnsignedBytevEXT"));
  if (getBytes == nullptr) {
    return 0;
  }
  while (glGetError() != GL_NO_ERROR) {
  }
  LUID luid{};
  getBytes(kDeviceLuid, reinterpret_cast<GLubyte*>(&luid));
  return glGetError() == GL_NO_ERROR ? packLuid(luid) : 0;
}

ComPtr<IDXGIAdapter1> findAdapter(std::int64_t luid) {
  ComPtr<IDXGIFactory1> factory;
  if (FAILED(CreateDXGIFactory1(IID_PPV_ARGS(&factory)))) {
    return nullptr;
  }
  ComPtr<IDXGIAdapter1> adapter;
  for (UINT i = 0; factory->EnumAdapters1(i, adapter.ReleaseAndGetAddressOf()) == S_OK; ++i) {
    DXGI_ADAPTER_DESC1 desc{};
    if (SUCCEEDED(adapter->GetDesc1(&desc)) && packLuid(desc.AdapterLuid) == luid) {
      return adapter;
    }
  }
  return nullptr;
}

} // namespace

std::int64_t adapterLuidOf(void* d3d11Device) noexcept {
  if (d3d11Device == nullptr) {
    return 0;
  }
  ComPtr<IDXGIDevice> dxgi;
  ComPtr<IDXGIAdapter> adapter;
  DXGI_ADAPTER_DESC desc{};
  if (FAILED(static_cast<IUnknown*>(d3d11Device)->QueryInterface(IID_PPV_ARGS(&dxgi))) ||
      FAILED(dxgi->GetAdapter(&adapter)) || FAILED(adapter->GetDesc(&desc))) {
    return 0;
  }
  return packLuid(desc.AdapterLuid);
}

struct InteropPublisher::Impl {
  explicit Impl(const GlApi& api) : gl(api) {}
  Impl(const Impl&) = delete;
  Impl& operator=(const Impl&) = delete;

  struct Capture {
    ComPtr<ID3D11Texture2D> texture;
    HANDLE object = nullptr; // the interop registration
    GLuint glTexture = 0;
    GLuint framebuffer = 0;
  };
  struct Shared {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<IDXGIKeyedMutex> mutex;
  };

  const GlApi& gl;
  DxApi dx;
  int width = 0;
  int height = 0;
  ComPtr<ID3D11Device> device;
  ComPtr<ID3D11DeviceContext> context;
  HANDLE interop = nullptr;
  std::array<Capture, kCaptures> captures;
  std::vector<Shared> shared;
  int publishesLeft = -1; // InteropFault::Publish; negative: no fault

  ~Impl() {
    for (Capture& c : captures) {
      if (c.framebuffer != 0) {
        gl.deleteFramebuffers(1, &c.framebuffer);
      }
      if (c.object != nullptr) {
        dx.unregisterObject(interop, c.object);
      }
      if (c.glTexture != 0) {
        glDeleteTextures(1, &c.glTexture);
      }
    }
    if (interop != nullptr) {
      dx.closeDevice(interop);
    }
  }

  std::string init(const InteropTarget& target) {
    if (target.forced == InteropFault::NoExtension || !dx.load()) {
      return "the OpenGL driver has no WGL_NV_DX_interop2";
    }
    const std::int64_t glLuid = glAdapterLuid();
    if (target.forced == InteropFault::AdapterMismatch || (glLuid != 0 && glLuid != target.adapterLuid)) {
      return "OBS and OpenGL use different graphics adapters";
    }
    const ComPtr<IDXGIAdapter1> adapter = findAdapter(target.adapterLuid);
    if (!adapter) {
      return "OBS's graphics adapter was not found";
    }
    HRESULT hr = D3D11CreateDevice(adapter.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, D3D11_CREATE_DEVICE_BGRA_SUPPORT, nullptr,
                                   0, D3D11_SDK_VERSION, &device, nullptr, &context);
    if (FAILED(hr)) {
      return withCode("no Direct3D 11 device for interop", static_cast<unsigned long>(hr));
    }
    for (const std::uint32_t handle : target.sharedHandles) {
      Shared s;
      hr = device->OpenSharedResource(reinterpret_cast<HANDLE>(static_cast<std::uintptr_t>(handle)), IID_PPV_ARGS(&s.texture));
      if (SUCCEEDED(hr)) {
        hr = s.texture.As(&s.mutex);
      }
      if (FAILED(hr)) {
        return withCode("OBS's shared texture could not be opened", static_cast<unsigned long>(hr));
      }
      D3D11_TEXTURE2D_DESC desc{};
      s.texture->GetDesc(&desc);
      // CopyResource ignores a copy between different sizes or format families without an error.
      if (desc.Width != static_cast<UINT>(width) || desc.Height != static_cast<UINT>(height) ||
          (desc.Format != DXGI_FORMAT_R8G8B8A8_TYPELESS && desc.Format != DXGI_FORMAT_R8G8B8A8_UNORM)) {
        return "OBS's shared texture has another size or format";
      }
      shared.push_back(std::move(s));
    }
    interop = dx.openDevice(device.Get());
    if (interop == nullptr) {
      return withCode("wglDXOpenDeviceNV failed", GetLastError());
    }
    for (Capture& c : captures) {
      if (std::string failed = initCapture(c, target.forced == InteropFault::Registration); !failed.empty()) {
        return failed;
      }
    }
    if (target.forced == InteropFault::Publish) {
      publishesLeft = target.publishFaultAfter;
    }
    return {};
  }

  std::string initCapture(Capture& c, bool fail) {
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width = static_cast<UINT>(width);
    desc.Height = static_cast<UINT>(height);
    desc.MipLevels = 1;
    desc.ArraySize = 1;
    desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
    desc.SampleDesc.Count = 1;
    desc.Usage = D3D11_USAGE_DEFAULT;
    desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
    const HRESULT hr = device->CreateTexture2D(&desc, nullptr, &c.texture);
    if (FAILED(hr)) {
      return withCode("no Direct3D 11 texture for interop", static_cast<unsigned long>(hr));
    }
    glGenTextures(1, &c.glTexture);
    c.object = fail ? nullptr : dx.registerObject(interop, c.texture.Get(), c.glTexture, GL_TEXTURE_2D, kAccessWriteDiscard);
    if (c.object == nullptr) {
      return withCode("wglDXRegisterObjectNV failed", fail ? 0 : GetLastError());
    }
    if (dx.lockObjects(interop, 1, &c.object) == FALSE) {
      return withCode("wglDXLockObjectsNV failed", GetLastError());
    }
    gl.genFramebuffers(1, &c.framebuffer);
    gl.bindFramebuffer(glc::kFramebuffer, c.framebuffer);
    gl.framebufferTexture2D(glc::kFramebuffer, glc::kColorAttachment0, GL_TEXTURE_2D, c.glTexture, 0);
    const bool complete = gl.checkFramebufferStatus(glc::kFramebuffer) == glc::kFramebufferComplete;
    gl.bindFramebuffer(glc::kFramebuffer, 0);
    if (dx.unlockObjects(interop, 1, &c.object) == FALSE) {
      return withCode("wglDXUnlockObjectsNV failed", GetLastError());
    }
    return complete ? std::string{} : "OpenGL cannot draw into the interop texture";
  }
};

InteropPublisher::InteropPublisher(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
InteropPublisher::~InteropPublisher() = default;

std::unique_ptr<InteropPublisher> InteropPublisher::create(const GlApi& gl, const InteropTarget& target, int width, int height,
                                                           std::string& reason) {
  auto impl = std::make_unique<Impl>(gl);
  impl->width = width;
  impl->height = height;
  reason = impl->init(target);
  if (!reason.empty()) {
    return nullptr;
  }
  return std::unique_ptr<InteropPublisher>(new InteropPublisher(std::move(impl)));
}

bool InteropPublisher::capture(const FrameTarget& from, std::size_t index, std::string& reason) {
  Impl& m = *impl_;
  Impl::Capture& c = m.captures[index];
  if (m.dx.lockObjects(m.interop, 1, &c.object) == FALSE) {
    reason = withCode("wglDXLockObjectsNV failed", GetLastError());
    return false;
  }
  m.gl.bindFramebuffer(glc::kReadFramebuffer, from.framebuffer());
  m.gl.bindFramebuffer(glc::kDrawFramebuffer, c.framebuffer);
  m.gl.blitFramebuffer(0, 0, m.width, m.height, 0, m.height, m.width, 0, GL_COLOR_BUFFER_BIT, GL_NEAREST);
  m.gl.bindFramebuffer(glc::kReadFramebuffer, 0);
  m.gl.bindFramebuffer(glc::kDrawFramebuffer, 0);
  if (m.dx.unlockObjects(m.interop, 1, &c.object) == FALSE) {
    reason = withCode("wglDXUnlockObjectsNV failed", GetLastError());
    return false;
  }
  return true;
}

InteropPublisher::Result InteropPublisher::publish(std::size_t index, std::size_t slot, std::string& reason) {
  Impl& m = *impl_;
  if (slot >= m.shared.size()) {
    reason = "OBS shared too few textures";
    return Result::Failed;
  }
  if (m.publishesLeft == 0) {
    reason = "forced publish failure";
    return Result::Failed;
  }
  const Impl::Shared& to = m.shared[slot];
  HRESULT hr = to.mutex->AcquireSync(0, 0);
  if (hr == static_cast<HRESULT>(WAIT_TIMEOUT)) {
    return Result::Busy;
  }
  if (hr != S_OK) { // WAIT_ABANDONED is a success code: the texture must be made again
    reason = withCode("the shared texture could not be locked", static_cast<unsigned long>(hr));
    return Result::Failed;
  }
  m.context->CopyResource(to.texture.Get(), m.captures[index].texture.Get());
  hr = to.mutex->ReleaseSync(0);
  if (hr != S_OK) {
    reason = withCode("the shared texture could not be unlocked", static_cast<unsigned long>(hr));
    return Result::Failed;
  }
  hr = m.device->GetDeviceRemovedReason(); // CopyResource itself reports nothing
  if (hr != S_OK) {
    reason = withCode("the interop device was lost", static_cast<unsigned long>(hr));
    return Result::Failed;
  }
  if (m.publishesLeft > 0) {
    --m.publishesLeft;
  }
  return Result::Published;
}

} // namespace milkdobs::engine
