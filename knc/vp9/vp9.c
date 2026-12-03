#include "vp9.h"
int hvr_vp9_split(const uint8_t *data, size_t size,
                  struct hvr_vp9_superframe *out) {
  if (!data || !size || !out)
    return -1;
  uint8_t marker = data[size - 1];
  if ((marker & 0xe0) != 0xc0) {
    out->count = 1;
    out->frames[0] = (struct hvr_vp9_frame_span){0, size};
    return 0;
  }
  unsigned count = (marker & 7) + 1, width = ((marker >> 3) & 3) + 1;
  size_t index = 2 + count * width;
  if (size < index || data[size - index] != marker)
    return -1;
  size_t pos = size - index + 1, offset = 0, limit = size - index;
  for (unsigned i = 0; i < count; i++) {
    uint32_t n = 0;
    for (unsigned j = 0; j < width; j++)
      n |= (uint32_t)data[pos++] << (8 * j);
    if (!n || n > limit - offset)
      return -1;
    out->frames[i] = (struct hvr_vp9_frame_span){offset, n};
    offset += n;
  }
  if (offset != limit)
    return -1;
  out->count = count;
  return 0;
}
static int bits(const uint8_t *d, size_t n, size_t *at, unsigned count,
                unsigned *v) {
  if (*at > n * 8 || count > n * 8 - *at)
    return -1;
  unsigned x = 0;
  for (unsigned i = 0; i < count; i++) {
    x = (x << 1) | ((d[*at / 8] >> (7 - (*at % 8))) & 1);
    (*at)++;
  }
  *v = x;
  return 0;
}
int hvr_vp9_prefix(const uint8_t *d, size_t n, struct hvr_vp9_prefix *out) {
  if (!d || !out || n > SIZE_MAX / 8)
    return -1;
  size_t at = 0;
  unsigned x, lo, hi;
  if (bits(d, n, &at, 2, &x) || x != 2 || bits(d, n, &at, 1, &lo) ||
      bits(d, n, &at, 1, &hi))
    return -1;
  out->profile = lo | (hi << 1);
  if (out->profile == 3 && (bits(d, n, &at, 1, &x) || x))
    return -1;
  if (bits(d, n, &at, 1, &out->show_existing))
    return -1;
  out->reference_index = 0;
  out->is_inter = 0;
  out->show_frame = 0;
  out->error_resilient = 0;
  if (out->show_existing)
    return bits(d, n, &at, 3, &out->reference_index);
  if (bits(d, n, &at, 1, &out->is_inter) ||
      bits(d, n, &at, 1, &out->show_frame) ||
      bits(d, n, &at, 1, &out->error_resilient))
    return -1;
  return 0;
}
int hvr_vp9_keyframe(const uint8_t *d, size_t n, struct hvr_vp9_keyframe *out) {
  if (!d || !out || n > SIZE_MAX / 8)
    return -1;
  size_t at = 0;
  unsigned x, lo, hi, profile, depth, colorspace, range = 0, sx = 1, sy = 1, w,
                                                  h, rw, rh, resilient;
  if (bits(d, n, &at, 2, &x) || x != 2 || bits(d, n, &at, 1, &lo) ||
      bits(d, n, &at, 1, &hi))
    return -1;
  profile = lo | (hi << 1);
  if (profile == 3 && (bits(d, n, &at, 1, &x) || x))
    return -1;
  if (bits(d, n, &at, 1, &x) || x || bits(d, n, &at, 1, &x) || x ||
      bits(d, n, &at, 1, &x) || bits(d, n, &at, 1, &resilient))
    return -1;
  if (bits(d, n, &at, 24, &x) || x != 0x498342)
    return -1;
  depth = 8;
  if (profile >= 2) {
    if (bits(d, n, &at, 1, &x))
      return -1;
    depth = x ? 12 : 10;
  }
  if (bits(d, n, &at, 3, &colorspace))
    return -1;
  if (colorspace != 7) {
    if (bits(d, n, &at, 1, &range))
      return -1;
    if (profile == 1 || profile == 3) {
      if (bits(d, n, &at, 1, &sx) || bits(d, n, &at, 1, &sy) ||
          bits(d, n, &at, 1, &x) || x)
        return -1;
    }
  } else {
    if (profile != 1 && profile != 3)
      return -1;
    sx = sy = 0;
    range = 1;
    if (bits(d, n, &at, 1, &x) || x)
      return -1;
  }
  if (bits(d, n, &at, 16, &w) || bits(d, n, &at, 16, &h) ||
      bits(d, n, &at, 1, &x))
    return -1;
  w++;
  h++;
  rw = w;
  rh = h;
  if (x) {
    if (bits(d, n, &at, 16, &rw) || bits(d, n, &at, 16, &rh))
      return -1;
    rw++;
    rh++;
  }
  *out = (struct hvr_vp9_keyframe){
      profile, depth, colorspace, range, sx, sy, w, h, rw, rh, resilient, at};
  return 0;
}
/* Parses the rest of a keyframe uncompressed header; no compressed symbols. */
static int read_delta(const uint8_t *d, size_t n, size_t *at, int *out) {
  unsigned present, value, sign;
  if (bits(d, n, at, 1, &present))
    return -1;
  *out = 0;
  if (!present)
    return 0;
  if (bits(d, n, at, 4, &value) || bits(d, n, at, 1, &sign))
    return -1;
  *out = sign ? -(int)value : (int)value;
  return 0;
}
static unsigned num_bits(unsigned x) {
  unsigned n = 0;
  while (x) {
    n++;
    x >>= 1;
  }
  return n;
}
static int read_header_tail(const uint8_t *d, size_t n,
                            struct hvr_vp9_key_header *out, size_t at) {
  unsigned x, flag;
  out->refresh_context = 0;
  out->parallel_mode = 1;
  if (!out->frame.error_resilient) {
    if (bits(d, n, &at, 1, &out->refresh_context) ||
        bits(d, n, &at, 1, &out->parallel_mode))
      return -1;
  }
  if (bits(d, n, &at, 2, &out->context_index) ||
      bits(d, n, &at, 6, &out->loop_filter_level) ||
      bits(d, n, &at, 3, &out->sharpness) || bits(d, n, &at, 1, &flag))
    return -1;
  out->loop_delta_enabled=flag;
  out->loop_delta_mask=0;
  for(unsigned i=0;i<6;i++)out->loop_deltas[i]=0;
  if (flag) {
    if (bits(d, n, &at, 1, &flag))
      return -1;
    if (flag)
      for (unsigned i = 0; i < 6; i++) {
        if (bits(d, n, &at, 1, &flag))
          return -1;
        if (flag) {
          unsigned value,sign;
          if(bits(d,n,&at,6,&value)||bits(d,n,&at,1,&sign))return -1;
          out->loop_delta_mask|=1u<<i;
          out->loop_deltas[i]=(int8_t)(sign?-(int)value:(int)value);
        }
      }
  }
  if (bits(d, n, &at, 8, &out->base_qindex))
    return -1;
  if (read_delta(d, n, &at, &out->y_dc_delta) ||
      read_delta(d, n, &at, &out->uv_dc_delta) ||
      read_delta(d, n, &at, &out->uv_ac_delta))
    return -1;
  if (bits(d, n, &at, 1, &flag))
    return -1;
  out->segmentation_enabled = flag;
  if (flag) {
    if (bits(d, n, &at, 1, &flag))
      return -1;
    if (flag) {
      for (unsigned i = 0; i < 7; i++) {
        if (bits(d, n, &at, 1, &x))
          return -1;
        if (x && bits(d, n, &at, 8, &x))
          return -1;
      }
      if (bits(d, n, &at, 1, &flag))
        return -1;
      if (flag)
        for (unsigned i = 0; i < 3; i++) {
          if (bits(d, n, &at, 1, &x))
            return -1;
          if (x && bits(d, n, &at, 8, &x))
            return -1;
        }
    }
    if (bits(d, n, &at, 1, &flag))
      return -1;
    if (flag) {
      if (bits(d, n, &at, 1, &x))
        return -1;
      const unsigned widths[4] = {8, 6, 2, 0};
      for (unsigned i = 0; i < 8; i++)
        for (unsigned j = 0; j < 4; j++) {
          if (bits(d, n, &at, 1, &x))
            return -1;
          if (x) {
            if (bits(d, n, &at, widths[j], &x))
              return -1;
            if (j < 2 && bits(d, n, &at, 1, &x))
              return -1;
          }
        }
    }
  }
  unsigned sb = (out->frame.width + 63) / 64, min = num_bits((sb - 1) / 64),
           max = num_bits(sb / 8), cols = min;
  if (max < min)
    return -1;
  while (cols < max) {
    if (bits(d, n, &at, 1, &x))
      return -1;
    if (!x)
      break;
    cols++;
  }
  out->tile_cols = 1u << cols;
  if (bits(d, n, &at, 1, &x))
    return -1;
  unsigned rows = x;
  if (rows) {
    if (bits(d, n, &at, 1, &x))
      return -1;
    rows += x;
  }
  out->tile_rows = 1u << rows;
  if (bits(d, n, &at, 16, &out->compressed_header_bytes))
    return -1;
  while (at & 7) {
    if (bits(d, n, &at, 1, &x) || x)
      return -1;
  }
  out->compressed_header_offset = at / 8;
  if (!out->compressed_header_bytes || out->compressed_header_offset > n ||
      out->compressed_header_bytes > n - out->compressed_header_offset)
    return -1;
  return 0;
}
int hvr_vp9_read_key_header(const uint8_t *d, size_t n,
                            struct hvr_vp9_key_header *out) {
  if (!out || hvr_vp9_keyframe(d, n, &out->frame))
    return -1;
  return read_header_tail(d, n, out, out->frame.bits_read);
}
int hvr_vp9_read_inter_header(const uint8_t *d, size_t n,
                              const struct hvr_vp9_reference refs[8],
                              struct hvr_vp9_inter_header *out) {
  if (!d || !refs || !out || n > SIZE_MAX / 8)
    return -1;
  size_t at = 0;
  unsigned x, lo, hi, show, err, intra = 0;
  if (bits(d, n, &at, 2, &x) || x != 2 || bits(d, n, &at, 1, &lo) ||
      bits(d, n, &at, 1, &hi))
    return -1;
  unsigned profile = lo | (hi << 1);
  if (profile == 3 && (bits(d, n, &at, 1, &x) || x))
    return -1;
  if (bits(d, n, &at, 1, &x))
    return -1;
  if (x)
    return -2;
  if (bits(d, n, &at, 1, &x) || x != 1 || bits(d, n, &at, 1, &show) ||
      bits(d, n, &at, 1, &err))
    return -1;
  if (!show && bits(d, n, &at, 1, &intra))
    return -1;
  if (intra)
    return -2;
  if (!err && bits(d, n, &at, 2, &x))
    return -1;
  if (bits(d, n, &at, 8, &out->refresh_flags))
    return -1;
  for (unsigned i = 0; i < 3; i++) {
    if (bits(d, n, &at, 3, &out->ref_index[i]) ||
        bits(d, n, &at, 1, &out->sign_bias[i]))
      return -1;
  }
  unsigned width = 0, height = 0;
  for (unsigned i = 0; i < 3; i++) {
    if (bits(d, n, &at, 1, &x))
      return -1;
    if (x) {
      width = refs[out->ref_index[i]].width;
      height = refs[out->ref_index[i]].height;
      if (!width || !height)
        return -1;
      break;
    }
  }
  if (!width) {
    if (bits(d, n, &at, 16, &width) || bits(d, n, &at, 16, &height))
      return -1;
    width++;
    height++;
  }
  unsigned rw = width, rh = height;
  if (bits(d, n, &at, 1, &x))
    return -1;
  if (x) {
    if (bits(d, n, &at, 16, &rw) || bits(d, n, &at, 16, &rh))
      return -1;
    rw++;
    rh++;
  }
  if (bits(d, n, &at, 1, &out->high_precision_mv) ||
      bits(d, n, &at, 1, &out->filter_switchable))
    return -1;
  out->filter_index = 0;
  if (!out->filter_switchable && bits(d, n, &at, 2, &out->filter_index))
    return -1;
  if (!out->filter_switchable && out->filter_index < 2)
    out->filter_index ^= 1;
  out->common.frame = (struct hvr_vp9_keyframe){0};
  out->common.frame.profile = profile;
  out->common.frame.width = width;
  out->common.frame.height = height;
  out->common.frame.render_width = rw;
  out->common.frame.render_height = rh;
  out->common.frame.error_resilient = err;
  out->show_frame = show;
  return read_header_tail(d, n, &out->common, at);
}
int hvr_vp9_key_tiles(const uint8_t *d, size_t n,
                      const struct hvr_vp9_key_header *h,
                      struct hvr_vp9_frame_span *tiles, size_t capacity,
                      size_t *count) {
  if (!d || !h || !tiles || !count || !h->tile_cols || !h->tile_rows ||
      h->tile_cols > 1024 || h->tile_rows > 4)
    return -1;
  size_t total = (size_t)h->tile_cols * h->tile_rows;
  if (total > capacity || h->compressed_header_offset > n ||
      h->compressed_header_bytes > n - h->compressed_header_offset)
    return -1;
  size_t p = h->compressed_header_offset + h->compressed_header_bytes;
  for (size_t i = 0; i < total; i++) {
    size_t size;
    if (i + 1 < total) {
      if (n - p < 4)
        return -1;
      size = ((uint32_t)d[p] << 24) | ((uint32_t)d[p + 1] << 16) |
             ((uint32_t)d[p + 2] << 8) | d[p + 3];
      p += 4;
    } else
      size = n - p;
    if (!size || size > n - p)
      return -1;
    tiles[i] = (struct hvr_vp9_frame_span){p, size};
    p += size;
  }
  if (p != n)
    return -1;
  *count = total;
  return 0;
}
