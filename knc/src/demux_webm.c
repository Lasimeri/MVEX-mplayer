/*
 * demux_webm.c -- From-Scratch On-Card EBML / WebM (Matroska) Demuxer for KNC 7120A.
 *
 * Parses the entire WebM file directly inside the 7120A's 12 GiB GDDR5 VRAM
 * with ZERO host CPU demuxing, ZERO libc, and ZERO x87:
 *   - EBML header + Segment + Info (TimecodeScale)
 *   - Tracks (auto-detects V_VP9 video track + dims, A_OPUS audio track + rate/ch)
 *   - Clusters (Timecode + SimpleBlock + BlockGroup->Block)
 *   - Indexes ALL video frames with exact PTS ms, keyframe flag, and GOP table
 *     (enabling 16-GOP parallel VP9 decode across the 7120A's 61 cores!)
 *   - Indexes ALL Opus audio packets with exact byte offset, size, and PTS ms.
 */
#include "decoders.h"
#include "knc_rt.h"
#include "vp9.h"

static uint64_t ebml_read_vint(const uint8_t *b, uint64_t end, uint64_t *pos, int strip_marker) {
    if (*pos >= end) return 0;
    uint8_t first = b[*pos];
    int len = 1;
    uint8_t mask = 0x80U;
    while (len <= 8 && !(first & mask)) {
        mask >>= 1;
        len++;
    }
    if (len > 8 || *pos + (uint64_t)len > end) {
        *pos = end;
        return 0;
    }
    uint64_t val = strip_marker ? (uint64_t)(first & (uint8_t)(mask - 1U)) : (uint64_t)first;
    for (int i = 1; i < len; i++) {
        val = (val << 8) | (uint64_t)b[*pos + (uint64_t)i];
    }
    *pos += (uint64_t)len;
    return val;
}

static uint64_t ebml_read_uint(const uint8_t *b, uint64_t pos, uint64_t len) {
    uint64_t v = 0;
    for (uint64_t i = 0; i < len && i < 8; i++) {
        v = (v << 8) | (uint64_t)b[pos + i];
    }
    return v;
}

static uint32_t ebml_read_f32_or_f64_as_u32_rate(const uint8_t *b, uint64_t pos, uint64_t len) {
    /* Pure integer IEEE-754 exponent/mantissa extraction for SamplingFrequency (ZERO x87!) */
    if (len == 4) {
        uint32_t u = ((uint32_t)b[pos] << 24) | ((uint32_t)b[pos + 1] << 16) |
                     ((uint32_t)b[pos + 2] << 8) | (uint32_t)b[pos + 3];
        int exp = (int)((u >> 23) & 0xFFU) - 127;
        uint32_t mant = (u & 0x7FFFFFU) | 0x800000U;
        if (exp < 0 || exp > 24) return 48000U;
        return (exp >= 23) ? (mant << (exp - 23)) : (mant >> (23 - exp));
    } else if (len == 8) {
        uint64_t u = ebml_read_uint(b, pos, 8);
        int exp = (int)((u >> 52) & 0x7FFU) - 1023;
        uint64_t mant = (u & 0x000FFFFFFFFFFFFFULL) | 0x0010000000000000ULL;
        if (exp < 0 || exp > 24) return 48000U;
        return (uint32_t)(mant >> (52 - exp));
    }
    return 48000U;
}

static void parse_track_entry(const uint8_t *d, uint64_t start, uint64_t end,
                              uint32_t *vid_trk, uint32_t *aud_trk,
                              uint32_t *vid_codec, uint32_t *aud_codec,
                              uint32_t *vid_w, uint32_t *vid_h,
                              uint64_t *vid_def_dur_ns,
                              const uint8_t **vid_extra, uint32_t *vid_extra_sz,
                              uint32_t *aud_rate, uint32_t *aud_ch) {
    uint32_t tnum = 0, ttype = 0, pw = 0, ph = 0, sr = 48000, ch = 2;
    uint32_t vc = MVEX_VCODEC_NONE, ac = MVEX_ACODEC_NONE;
    uint64_t def_dur = 0;
    const uint8_t *cpriv = (const uint8_t *)0;
    uint32_t cpriv_sz = 0;
    uint64_t pos = start;
    while (pos < end) {
        uint64_t id  = ebml_read_vint(d, end, &pos, 0);
        uint64_t len = ebml_read_vint(d, end, &pos, 1);
        if (pos + len > end) break;
        if (id == 0xD7) {
            tnum = (uint32_t)ebml_read_uint(d, pos, len);
        } else if (id == 0x83) {
            ttype = (uint32_t)ebml_read_uint(d, pos, len);
        } else if (id == 0x23E383ULL) { /* DefaultDuration (ns) */
            def_dur = ebml_read_uint(d, pos, len);
        } else if (id == 0x63A2ULL) { /* CodecPrivate */
            cpriv = d + pos;
            cpriv_sz = (uint32_t)len;
        } else if (id == 0x86) { /* CodecID */
            if (len >= 5 && knc_memcmp(d + pos, "V_VP9", 5) == 0) vc = MVEX_VCODEC_VP9;
            else if (len >= 16 && knc_memcmp(d + pos, "V_MPEGH/ISO/HEVC", 16) == 0) vc = MVEX_VCODEC_HEVC;
            else if (len >= 6 && knc_memcmp(d + pos, "A_OPUS", 6) == 0) ac = MVEX_ACODEC_OPUS;
            else if (len >= 5 && knc_memcmp(d + pos, "A_DTS", 5) == 0) ac = MVEX_ACODEC_DTS;
        } else if (id == 0xE0) { /* Video */
            uint64_t vp = pos, vend = pos + len;
            while (vp < vend) {
                uint64_t vid = ebml_read_vint(d, vend, &vp, 0);
                uint64_t vlen = ebml_read_vint(d, vend, &vp, 1);
                if (vp + vlen > vend) break;
                if (vid == 0xB0) pw = (uint32_t)ebml_read_uint(d, vp, vlen);
                else if (vid == 0xBA) ph = (uint32_t)ebml_read_uint(d, vp, vlen);
                vp += vlen;
            }
        } else if (id == 0xE1) { /* Audio */
            uint64_t ap = pos, aend = pos + len;
            while (ap < aend) {
                uint64_t aid = ebml_read_vint(d, aend, &ap, 0);
                uint64_t alen = ebml_read_vint(d, aend, &ap, 1);
                if (ap + alen > aend) break;
                if (aid == 0xB5) sr = ebml_read_f32_or_f64_as_u32_rate(d, ap, alen);
                else if (aid == 0x9F) ch = (uint32_t)ebml_read_uint(d, ap, alen);
                ap += alen;
            }
        }
        pos += len;
    }
    if (ttype == 1 && vc != MVEX_VCODEC_NONE && tnum > 0) {
        *vid_trk = tnum;
        *vid_codec = vc;
        if (pw > 0) *vid_w = pw;
        if (ph > 0) *vid_h = ph;
        if (def_dur > 0) *vid_def_dur_ns = def_dur;
        if (cpriv && cpriv_sz > 0) { *vid_extra = cpriv; *vid_extra_sz = cpriv_sz; }
    } else if (ttype == 2 && ac != MVEX_ACODEC_NONE && tnum > 0) {
        *aud_trk = tnum;
        *aud_codec = ac;
        *aud_rate = sr;
        *aud_ch   = ch;
    }
}

static uint32_t hevc_packet_is_irap(const uint8_t *p, uint64_t plen, uint32_t len_bytes) {
    if (len_bytes < 1 || len_bytes > 4) len_bytes = 4;
    uint64_t off = 0;
    while (off + len_bytes + 2 <= plen) {
        uint32_t nsz = 0;
        for (uint32_t i = 0; i < len_bytes; i++) nsz = (nsz << 8) | p[off + i];
        off += len_bytes;
        if (nsz == 0 || off + nsz > plen) break;
        uint32_t ntype = (p[off] >> 1) & 0x3FU;
        if (ntype >= 16U && ntype <= 21U) return 1U; /* BLA / IDR / CRA */
        off += nsz;
    }
    return 0U;
}

int mvex_webm_parse(struct mvex_media_ctx *ctx) {
    const uint8_t *d = ctx->file_data;
    uint64_t sz = ctx->file_size;
    if (sz < 32 || d[0] != 0x1A || d[1] != 0x45 || d[2] != 0xDF || d[3] != 0xA3) {
        return -1;
    }

    uint64_t tc_scale_ns = 1000000ULL; /* default 1 ms per tick */
    uint32_t vid_trk = 0, aud_trk = 0;
    uint32_t vid_codec = MVEX_VCODEC_NONE, aud_codec = MVEX_ACODEC_NONE;
    uint32_t vid_w = 0, vid_h = 0, aud_rate = 48000, aud_ch = 2;
    uint64_t vid_def_dur_ns = 0;
    const uint8_t *vid_extra = (const uint8_t *)0;
    uint32_t vid_extra_sz = 0;
    uint32_t hevc_nal_len_bytes = 4U;

    /* Allocate generous frame/packet/GOP index arrays in GDDR5 VRAM */
    ctx->cap_vframes = 262144U;
    ctx->vframes = (struct mvex_chunk_ref *)knc_vram_alloc_media(
        (size_t)ctx->cap_vframes * sizeof(struct mvex_chunk_ref));
    ctx->cap_aframes = 262144U;
    ctx->aframes = (struct mvex_chunk_ref *)knc_vram_alloc_media(
        (size_t)ctx->cap_aframes * sizeof(struct mvex_chunk_ref));
    ctx->cap_gops = 8192U;
    ctx->gops = (struct mvex_gop_span *)knc_vram_alloc_media(
        (size_t)ctx->cap_gops * sizeof(struct mvex_gop_span));
    if (!ctx->vframes || !ctx->aframes || !ctx->gops) return -1;

    uint64_t pos = 0;
    while (pos < sz) {
        uint64_t id_pos = pos;
        uint64_t id  = ebml_read_vint(d, sz, &pos, 0);
        uint64_t len = ebml_read_vint(d, sz, &pos, 1);
        if (id == 0x18538067ULL) {
            /* Segment: descend into its children */
            continue;
        }
        if (id == 0x1549A966ULL && pos + len <= sz) { /* Info */
            uint64_t ip = pos, iend = pos + len;
            while (ip < iend) {
                uint64_t iid = ebml_read_vint(d, iend, &ip, 0);
                uint64_t ilen = ebml_read_vint(d, iend, &ip, 1);
                if (ip + ilen > iend) break;
                if (iid == 0x2AD7B1ULL) tc_scale_ns = ebml_read_uint(d, ip, ilen);
                ip += ilen;
            }
            pos += len;
            continue;
        }
        if (id == 0x1654AE6BULL && pos + len <= sz) { /* Tracks */
            uint64_t tp = pos, tend = pos + len;
            while (tp < tend) {
                uint64_t tid = ebml_read_vint(d, tend, &tp, 0);
                uint64_t tlen = ebml_read_vint(d, tend, &tp, 1);
                if (tp + tlen > tend) break;
                if (tid == 0xAEULL) {
                    parse_track_entry(d, tp, tp + tlen,
                                      &vid_trk, &aud_trk, &vid_codec, &aud_codec,
                                      &vid_w, &vid_h, &vid_def_dur_ns,
                                      &vid_extra, &vid_extra_sz, &aud_rate, &aud_ch);
                    if (vid_codec == MVEX_VCODEC_HEVC && vid_extra && vid_extra_sz >= 22) {
                        hevc_nal_len_bytes = (uint32_t)(vid_extra[21] & 3U) + 1U;
                    }
                }
                tp += tlen;
            }
            pos += len;
            continue;
        }
        if (id == 0x1F43B675ULL) { /* Cluster */
            uint64_t cend = (len == 0x00FFFFFFFFFFFFFFULL || pos + len > sz) ? sz : (pos + len);
            uint64_t cluster_tc = 0;
            while (pos < cend) {
                uint64_t cid  = ebml_read_vint(d, cend, &pos, 0);
                uint64_t clen = ebml_read_vint(d, cend, &pos, 1);
                if (pos + clen > cend) { pos = cend; break; }
                if (cid == 0xE7ULL) { /* Cluster Timecode */
                    cluster_tc = ebml_read_uint(d, pos, clen);
                } else if (cid == 0xA3ULL || cid == 0xA0ULL) {
                    uint64_t blk_start = pos, blk_end = pos + clen;
                    if (cid == 0xA0ULL) { /* BlockGroup: locate Block (0xA1) inside */
                        uint64_t gp = pos;
                        blk_start = blk_end;
                        while (gp < blk_end) {
                            uint64_t gid = ebml_read_vint(d, blk_end, &gp, 0);
                            uint64_t glen = ebml_read_vint(d, blk_end, &gp, 1);
                            if (gp + glen > blk_end) break;
                            if (gid == 0xA1ULL) { blk_start = gp; blk_end = gp + glen; break; }
                            gp += glen;
                        }
                    }
                    if (blk_start < blk_end) {
                        uint64_t bp = blk_start;
                        uint32_t trk = (uint32_t)ebml_read_vint(d, blk_end, &bp, 1);
                        if (bp + 3 <= blk_end) {
                            int16_t rel_tc = (int16_t)(((uint16_t)d[bp] << 8) | d[bp + 1]);
                            uint8_t flags  = d[bp + 2];
                            bp += 3;
                            uint64_t plen = blk_end - bp;
                            int64_t abs_tc = (int64_t)cluster_tc + (int64_t)rel_tc;
                            if (abs_tc < 0) abs_tc = 0;
                            uint64_t pts_ms = ((uint64_t)abs_tc * tc_scale_ns) / 1000000ULL;

                            if (trk == vid_trk && plen > 0 && ctx->num_vframes < ctx->cap_vframes) {
                                uint32_t is_key = ((flags & 0x80U) != 0) ? 1U : 0U;
                                const uint8_t *vp = d + bp;
                                if (vid_codec == MVEX_VCODEC_VP9) {
                                    if ((vp[0] & 0xC0U) == 0x80U && !((vp[0] >> 3) & 1U) && (((vp[0] >> 2) & 1U) == 0)) {
                                        is_key = 1U;
                                    }
                                } else if (vid_codec == MVEX_VCODEC_HEVC) {
                                    if (hevc_packet_is_irap(vp, plen, hevc_nal_len_bytes)) {
                                        is_key = 1U;
                                    }
                                }
                                uint32_t fidx = ctx->num_vframes++;
                                ctx->vframes[fidx].offset = bp;
                                ctx->vframes[fidx].size   = (uint32_t)plen;
                                ctx->vframes[fidx].pts_ms = (uint32_t)pts_ms;
                                ctx->vframes[fidx].flags  = is_key;

                                if (is_key || ctx->num_gops == 0) {
                                    if (ctx->num_gops > 0) {
                                        ctx->gops[ctx->num_gops - 1U].end_frame = fidx;
                                    }
                                    if (ctx->num_gops < ctx->cap_gops) {
                                        ctx->gops[ctx->num_gops].start_frame = fidx;
                                        ctx->gops[ctx->num_gops].end_frame   = fidx + 1U;
                                        ctx->num_gops++;
                                    }
                                } else {
                                    ctx->gops[ctx->num_gops - 1U].end_frame = fidx + 1U;
                                }
                            } else if (trk == aud_trk && plen > 0 && ctx->num_aframes < ctx->cap_aframes) {
                                uint32_t aidx = ctx->num_aframes++;
                                ctx->aframes[aidx].offset = bp;
                                ctx->aframes[aidx].size   = (uint32_t)plen;
                                ctx->aframes[aidx].pts_ms = (uint32_t)pts_ms;
                                ctx->aframes[aidx].flags  = d[bp]; /* TOC byte */
                            }
                        }
                    }
                }
                pos += clen;
            }
            continue;
        }
        if (pos == id_pos || pos + len > sz) break;
        pos += len;
    }

    if (ctx->num_vframes == 0 && ctx->num_aframes == 0) return -1;

    ctx->vcodec           = vid_codec;
    ctx->acodec           = aud_codec;
    ctx->bit_depth        = 8U;
    ctx->v_extradata      = vid_extra;
    ctx->v_extradata_size = vid_extra_sz;
    ctx->fmt              = (vid_codec == MVEX_VCODEC_HEVC || aud_codec == MVEX_ACODEC_DTS)
                                ? MVEX_FMT_MKV : MVEX_FMT_WEBM;
    ctx->has_video        = (ctx->num_vframes > 0) ? 1U : 0U;
    ctx->has_audio        = (ctx->num_aframes > 0) ? 1U : 0U;
    ctx->limited_range    = 1U; /* Default: BT.709 limited range */
    if (ctx->num_vframes > 0 && vid_codec == MVEX_VCODEC_VP9) {
        /* Inspect first VP9 keyframe uncompressed header for exact ITU color matrix & range */
        const uint8_t *kf_pkt = ctx->file_data + ctx->vframes[0].offset;
        size_t kf_sz = ctx->vframes[0].size;
        struct hvr_vp9_superframe sf;
        if (hvr_vp9_split(kf_pkt, kf_sz, &sf) == 0 && sf.count > 0) {
            kf_pkt += sf.frames[0].offset;
            kf_sz   = sf.frames[0].size;
        }
        struct hvr_vp9_keyframe kf;
        if (hvr_vp9_keyframe(kf_pkt, kf_sz, &kf) == 0) {
            if (kf.colorspace == 1U) {
                ctx->limited_range = kf.full_range ? 0U : 3U; /* BT.601 full / limited */
            } else {
                ctx->limited_range = kf.full_range ? 2U : 1U; /* BT.709 full / limited */
            }
        }
    }
    ctx->src_w         = (vid_w > 0) ? vid_w : 1920U;
    ctx->src_h         = (vid_h > 0) ? vid_h : 1080U;

    /* Derive exact rational FPS from DefaultDuration or frame PTS span (handles 60, 59.94, 30, 24) */
    ctx->fps_num = 60U;
    ctx->fps_den = 1U;
    if (vid_def_dur_ns >= 8000000ULL && vid_def_dur_ns <= 100000000ULL) {
        if (vid_def_dur_ns >= 16675000ULL && vid_def_dur_ns <= 16692000ULL) {
            ctx->fps_num = 60000U; ctx->fps_den = 1001U;
        } else if (vid_def_dur_ns >= 16658000ULL && vid_def_dur_ns <= 16674999ULL) {
            ctx->fps_num = 60U; ctx->fps_den = 1U;
        } else {
            ctx->fps_num = (uint32_t)((1000000000000ULL + vid_def_dur_ns / 2ULL) / vid_def_dur_ns);
            ctx->fps_den = 1000U;
        }
    } else if (ctx->num_vframes >= 60U) {
        uint64_t span_ms = (uint64_t)ctx->vframes[ctx->num_vframes - 1U].pts_ms -
                           (uint64_t)ctx->vframes[0].pts_ms;
        if (span_ms > 0) {
            uint64_t fps_x1000 = ((uint64_t)(ctx->num_vframes - 1U) * 1000000ULL + span_ms / 2ULL) / span_ms;
            if (fps_x1000 >= 59900ULL && fps_x1000 <= 59970ULL) {
                ctx->fps_num = 60000U; ctx->fps_den = 1001U;
            } else if (fps_x1000 >= 59971ULL && fps_x1000 <= 60050ULL) {
                ctx->fps_num = 60U; ctx->fps_den = 1U;
            } else if (fps_x1000 >= 10000ULL && fps_x1000 <= 120000ULL) {
                ctx->fps_num = (uint32_t)fps_x1000;
                ctx->fps_den = 1000U;
            }
        }
    }

    if (ctx->has_audio) {
        ctx->audio_rate = (aud_rate > 0) ? aud_rate : 48000U;
        ctx->audio_ch   = (aud_ch > 0) ? aud_ch : 2U;
        ctx->audio_bits = 32U;
        if (aud_codec == MVEX_ACODEC_DTS) {
            ctx->total_audio_frames = (uint64_t)ctx->num_aframes * 512ULL; /* 512 samples/frame @ 48 kHz */
        } else {
            ctx->total_audio_frames = (uint64_t)ctx->num_aframes * 960ULL; /* 20ms CELT @ 48 kHz */
        }
    }

    if (vid_codec == MVEX_VCODEC_HEVC) {
        if (aud_codec == MVEX_ACODEC_DTS) {
            knc_strncpy_z(ctx->desc, "MKV HEVC + DTS Core (512-bit KNC MVEX Multi-GOP)", sizeof(ctx->desc));
        } else {
            knc_strncpy_z(ctx->desc, "MKV HEVC + Opus-CELT (512-bit KNC MVEX Multi-GOP)", sizeof(ctx->desc));
        }
    } else {
        knc_strncpy_z(ctx->desc, "WebM VP9 + Opus-CELT (60-Core Multi-GOP KNC 512-bit MVEX)", sizeof(ctx->desc));
    }
    return 0;
}
