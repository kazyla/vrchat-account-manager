// Moteur natif — images : lecture / écriture PNG via WIC (composant de Windows), redimensionnement bilinéaire
// identique à celui de jimp (même résultat que la version Node.js), modèles intégrés en ressources de la DLL.
#pragma once
#include <initguid.h>
#include <objbase.h>
#include <wincodec.h>
#include "base.hpp"

namespace vam {

// Module de la DLL (pour ses ressources) : défini par DllMain.
inline HMODULE& selfModule() {
  static HMODULE h = nullptr;
  return h;
}

struct Rgba {
  int w = 0, h = 0;
  std::vector<uint8_t> px;  // w*h*4 : R, G, B, A (non prémultiplié)
};

namespace image {

struct ComInit {
  bool ok;
  ComInit() { ok = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)); }
  ~ComInit() {
    if (ok)
      CoUninitialize();
  }
};

template <class T>
struct Com {
  T* p = nullptr;
  ~Com() {
    if (p)
      p->Release();
  }
  T** operator&() { return &p; }
  T* operator->() { return p; }
  operator bool() const { return p != nullptr; }
};

inline IWICImagingFactory* factory() {
  IWICImagingFactory* f = nullptr;
  CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, (void**)&f);
  return f;
}

inline bool decodeFrom(IWICImagingFactory* f, IWICBitmapDecoder* dec, Rgba& out) {
  Com<IWICBitmapFrameDecode> frame;
  if (FAILED(dec->GetFrame(0, &frame)))
    return false;
  Com<IWICFormatConverter> conv;
  if (FAILED(f->CreateFormatConverter(&conv)))
    return false;
  if (FAILED(conv->Initialize(frame.p, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                              WICBitmapPaletteTypeCustom)))
    return false;
  UINT w = 0, h = 0;
  conv->GetSize(&w, &h);
  if (!w || !h || w > 20000 || h > 20000)
    return false;
  out.w = (int)w;
  out.h = (int)h;
  out.px.assign((size_t)w * h * 4, 0);
  return SUCCEEDED(conv->CopyPixels(nullptr, w * 4, (UINT)out.px.size(), out.px.data()));
}

inline bool loadFile(const std::wstring& file, Rgba& out) {
  ComInit com;
  Com<IWICImagingFactory> f;
  f.p = factory();
  if (!f)
    return false;
  Com<IWICBitmapDecoder> dec;
  if (FAILED(f->CreateDecoderFromFilename(file.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &dec)))
    return false;
  return decodeFrom(f.p, dec.p, out);
}

inline bool loadMemory(const void* data, size_t size, Rgba& out) {
  ComInit com;
  Com<IWICImagingFactory> f;
  f.p = factory();
  if (!f)
    return false;
  Com<IWICStream> st;
  if (FAILED(f->CreateStream(&st)) || FAILED(st->InitializeFromMemory((BYTE*)data, (DWORD)size)))
    return false;
  Com<IWICBitmapDecoder> dec;
  if (FAILED(f->CreateDecoderFromStream(st.p, nullptr, WICDecodeMetadataCacheOnDemand, &dec)))
    return false;
  return decodeFrom(f.p, dec.p, out);
}

/** Écrit un PNG (pixels BGRA, alpha forcé à 255). */
inline bool savePng(const std::wstring& file, int w, int h, const std::vector<uint8_t>& bgra) {
  ComInit com;
  Com<IWICImagingFactory> f;
  f.p = factory();
  if (!f)
    return false;
  std::wstring tmp = file + L".tmp";
  Com<IWICStream> st;
  if (FAILED(f->CreateStream(&st)) || FAILED(st->InitializeFromFilename(tmp.c_str(), GENERIC_WRITE)))
    return false;
  bool ok = false;
  {
    Com<IWICBitmapEncoder> enc;
    if (SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
        SUCCEEDED(enc->Initialize(st.p, WICBitmapEncoderNoCache))) {
      Com<IWICBitmapFrameEncode> frame;
      Com<IPropertyBag2> props;
      if (SUCCEEDED(enc->CreateNewFrame(&frame, &props)) && SUCCEEDED(frame->Initialize(props.p)) &&
          SUCCEEDED(frame->SetSize((UINT)w, (UINT)h))) {
        WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
        std::vector<uint8_t> px = bgra;
        for (size_t i = 3; i < px.size(); i += 4)
          px[i] = 255;
        if (SUCCEEDED(frame->SetPixelFormat(&fmt)) && IsEqualGUID(fmt, GUID_WICPixelFormat32bppBGRA) &&
            SUCCEEDED(frame->WritePixels((UINT)h, (UINT)w * 4, (UINT)px.size(), px.data())) &&
            SUCCEEDED(frame->Commit()) && SUCCEEDED(enc->Commit()))
          ok = true;
      }
    }
  }
  st.p->Release();
  st.p = nullptr;
  if (!ok) {
    DeleteFileW(tmp.c_str());
    return false;
  }
  return MoveFileExW(tmp.c_str(), file.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

/** Redimensionnement bilinéaire, reproduit à l'identique de jimp (RESIZE_BILINEAR). */
inline Rgba resizeBilinear(const Rgba& src, int wDst, int hDst) {
  Rgba dst;
  dst.w = wDst;
  dst.h = hDst;
  dst.px.assign((size_t)wDst * hDst * 4, 0);
  const int wSrc = src.w, hSrc = src.h;
  auto interpolate = [](double k, double kMin, double vMin, double kMax, double vMax) -> double {
    if (kMin == kMax)
      return vMin;
    return std::floor((k - kMin) * vMax + (kMax - k) * vMin + 0.5);
  };
  auto clamp8 = [](double v) -> uint8_t { return (uint8_t)std::max(0.0, std::min(255.0, v)); };
  for (int i = 0; i < hDst; i++) {
    for (int j = 0; j < wDst; j++) {
      size_t posDst = ((size_t)i * wDst + j) * 4;
      double x = (double)j * wSrc / wDst;
      int xMin = (int)std::floor(x), xMax = std::min((int)std::ceil(x), wSrc - 1);
      double y = (double)i * hSrc / hDst;
      int yMin = (int)std::floor(y), yMax = std::min((int)std::ceil(y), hSrc - 1);
      for (int off = 0; off < 4; off++) {
        double vMin = interpolate(x, xMin, src.px[((size_t)yMin * wSrc + xMin) * 4 + off], xMax,
                                  src.px[((size_t)yMin * wSrc + xMax) * 4 + off]);
        if (yMax == yMin) {
          dst.px[posDst + off] = clamp8(vMin);
        } else {
          double vMax = interpolate(x, xMin, src.px[((size_t)yMax * wSrc + xMin) * 4 + off], xMax,
                                    src.px[((size_t)yMax * wSrc + xMax) * 4 + off]);
          dst.px[posDst + off] = clamp8(interpolate(y, yMin, vMin, yMax, vMax));
        }
      }
    }
  }
  return dst;
}

// ---------- modèles intégrés (ressources RCDATA de la DLL, nommées d'après l'identifiant de l'étape) ----------
inline bool builtinData(const std::string& id, const void*& data, size_t& size) {
  HMODULE m = selfModule();
  HRSRC r = FindResourceW(m, W(id).c_str(), RT_RCDATA);
  if (!r)
    return false;
  HGLOBAL g = LoadResource(m, r);
  if (!g)
    return false;
  data = LockResource(g);
  size = SizeofResource(m, r);
  return data && size;
}
inline bool hasBuiltin(const std::string& id) {
  const void* d;
  size_t s;
  return builtinData(id, d, s);
}

}  // namespace image
}  // namespace vam
