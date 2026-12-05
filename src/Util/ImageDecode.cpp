#include "Util/ImageDecode.h"

#include <windows.h>
#include <wincodec.h>

#pragma comment(lib, "windowscodecs.lib")
#pragma comment(lib, "ole32.lib")

namespace ImageDecode {
namespace {

// Envoltorio minimo para no repetir Release() en cada salida.
template <typename T>
struct Com {
  T* p = nullptr;
  Com() = default;
  ~Com() {
    if (p) p->Release();
  }
  T** operator&() { return &p; }
  T* operator->() const { return p; }
  explicit operator bool() const { return p != nullptr; }
  Com(const Com&) = delete;
  Com& operator=(const Com&) = delete;
};

}  // namespace

bool FromMemory(const std::string& bytes, int* outW, int* outH,
                std::vector<unsigned char>* outRgba, std::string* error) {
  if (outW) *outW = 0;
  if (outH) *outH = 0;
  if (outRgba) outRgba->clear();
  if (bytes.size() < 8) {
    if (error) *error = "imagen vacia";
    return false;
  }

  // COM en el hilo que llama (el de trabajo, no el del juego). Si ya estaba
  // inicializado con otro modelo, se sigue igual: WIC no lo necesita para
  // decodificar desde memoria.
  const HRESULT hrInit = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  const bool uninit = SUCCEEDED(hrInit);

  Com<IWICImagingFactory> factory;
  HRESULT hr = CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&factory));
  if (FAILED(hr) || !factory) {
    if (error) *error = "WIC no disponible";
    if (uninit) CoUninitialize();
    return false;
  }

  Com<IWICStream> stream;
  if (FAILED(factory->CreateStream(&stream)) || !stream) {
    if (error) *error = "WIC: sin stream";
    if (uninit) CoUninitialize();
    return false;
  }
  if (FAILED(stream->InitializeFromMemory((BYTE*)bytes.data(), (DWORD)bytes.size()))) {
    if (error) *error = "WIC: memoria no inicializable";
    if (uninit) CoUninitialize();
    return false;
  }

  Com<IWICBitmapDecoder> decoder;
  if (FAILED(factory->CreateDecoderFromStream(stream.p, nullptr, WICDecodeMetadataCacheOnDemand,
                                              &decoder)) ||
      !decoder) {
    if (error) *error = "no es una imagen";
    if (uninit) CoUninitialize();
    return false;
  }

  Com<IWICBitmapFrameDecode> frame;
  if (FAILED(decoder->GetFrame(0, &frame)) || !frame) {   // primer fotograma
    if (error) *error = "imagen sin fotogramas";
    if (uninit) CoUninitialize();
    return false;
  }

  Com<IWICFormatConverter> conv;
  if (FAILED(factory->CreateFormatConverter(&conv)) || !conv) {
    if (error) *error = "WIC: sin conversor";
    if (uninit) CoUninitialize();
    return false;
  }
  if (FAILED(conv->Initialize(frame.p, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone,
                              nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
    if (error) *error = "WIC: conversion fallida";
    if (uninit) CoUninitialize();
    return false;
  }

  UINT w = 0, h = 0;
  if (FAILED(conv->GetSize(&w, &h)) || w == 0 || h == 0) {
    if (error) *error = "imagen sin tamano";
    if (uninit) CoUninitialize();
    return false;
  }
  // Tope de cordura: un avatar no pasa de 256x256.
  if (w > 1024 || h > 1024) {
    if (error) *error = "imagen demasiado grande";
    if (uninit) CoUninitialize();
    return false;
  }

  const UINT stride = w * 4u;
  std::vector<unsigned char> pixels((size_t)stride * h);
  if (FAILED(conv->CopyPixels(nullptr, stride, (UINT)pixels.size(), pixels.data()))) {
    if (error) *error = "WIC: lectura de pixeles fallida";
    if (uninit) CoUninitialize();
    return false;
  }

  if (outW) *outW = (int)w;
  if (outH) *outH = (int)h;
  if (outRgba) *outRgba = std::move(pixels);
  if (error) error->clear();
  if (uninit) CoUninitialize();
  return true;
}

}  // namespace ImageDecode
