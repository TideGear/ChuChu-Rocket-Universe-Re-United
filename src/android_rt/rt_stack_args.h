// Engine calls with more than eight integer arguments. The rest go on the stack, where the game (iPhone rules) packs them at
// their own size, but Unity for Android reads one per 8 bytes. Unity then sees wrong values. These take the packed form and
// pass the arguments on in Android's. Calls whose stack arguments are single, or alternate with pointers, look the same in both.
#pragma once
#include <stdint.h>
#include <string.h>

namespace stack_args {
using P = void*;
using W = uint64_t;                                          // eight bytes of packed arguments
inline int at(W w, int byte) { return static_cast<int>(static_cast<uint32_t>(w >> (8 * byte))); }
inline int flag(W w, int byte) { return static_cast<int>((w >> (8 * byte)) & 0xFF); }

// Graphics.CopyTexture_Region(src, element, mip, x, y, w, h, dst | int element, mip, x, y)
inline P g_copy_region;
inline void copy_region(P src, int se, int sm, int sx, int sy, int w, int h, P dst, W a, W b) {
  reinterpret_cast<void (*)(P, int, int, int, int, int, int, P, int, int, int, int)>(g_copy_region)(
      src, se, sm, sx, sy, w, h, dst, at(a, 0), at(a, 4), at(b, 0), at(b, 4));
}

// CommandBuffer.CopyTexture_Internal(this, src, element, mip, x, y, w, h | dst&, int element, mip, x, y, mode)
inline P g_copy_buffer;
inline void copy_buffer(P self, P src, int se, int sm, int sx, int sy, int w, int h, P dst, W a, W b, W c) {
  reinterpret_cast<void (*)(P, P, int, int, int, int, int, int, P, int, int, int, int, int)>(g_copy_buffer)(
      self, src, se, sm, sx, sy, w, h, dst, at(a, 0), at(a, 4), at(b, 0), at(b, 4), at(c, 0));
}

// CommandBuffer.GetTemporaryRT(this, id, w, h, depth, filter, format, samples | bool randomWrite, int memoryless, bool dynamicScale)
inline P g_temporary;
inline void temporary(P self, int id, int w, int h, int depth, int filter, int format, int samples, W a, W b) {
  reinterpret_cast<void (*)(P, int, int, int, int, int, int, int, int, int, int)>(g_temporary)(
      self, id, w, h, depth, filter, format, samples, flag(a, 0), at(a, 4), flag(b, 0));
}

// TextGenerator.Populate_Internal_Injected(this, text, font, color&, size, style, rich, bestFit
//   | int min, max, vertical, horizontal, bool bounds, int anchor, bool outOfBounds, byGeometry, uint& error), with six floats in registers
inline P g_populate;
inline int populate(P self, P text, P font, P color, int size, float scale, float spacing, int style, int rich, int fit,
                    W a, W b, W c, float ex, float ey, float px, float py, W d, P error) {
  return reinterpret_cast<bool (*)(P, P, P, P, int, float, float, int, int, int, int, int, int, int, int, int, float, float, float,
                                   float, int, int, P)>(g_populate)(
      self, text, font, color, size, scale, spacing, style, rich & 0xFF, fit & 0xFF, at(a, 0), at(a, 4), at(b, 0), at(b, 4),
      flag(c, 0), at(c, 4), ex, ey, px, py, flag(d, 0), flag(d, 1), error);
}

// What to register for an engine call: `method` itself unless it needs one of the above.
inline P wrap(const char* name, P method) {
  if (!name || !method) return method;
  struct { const char* name; P* real; P with; } const all[] = {
      {"UnityEngine.Graphics::CopyTexture_Region", &g_copy_region, reinterpret_cast<P>(copy_region)},
      {"UnityEngine.Rendering.CommandBuffer::CopyTexture_Internal", &g_copy_buffer, reinterpret_cast<P>(copy_buffer)},
      {"UnityEngine.Rendering.CommandBuffer::GetTemporaryRT", &g_temporary, reinterpret_cast<P>(temporary)},
      {"UnityEngine.TextGenerator::Populate_Internal_Injected", &g_populate, reinterpret_cast<P>(populate)},
  };
  for (auto& e : all) {
    size_t n = strlen(e.name);
    if (strncmp(name, e.name, n) || (name[n] && name[n] != '(')) continue;
    *e.real = method;
    return e.with;
  }
  return method;
}
}  // namespace stack_args
