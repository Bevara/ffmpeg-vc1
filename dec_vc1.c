/*
 *			GPAC - Multimedia Framework C SDK
 *
 *  This file is part of GPAC / VC-1 and Windows Media Video 9 decoder filter.
 *
 *  The decoders are those of FFmpeg's libavcodec, built alone. The configuration
 *  is the one a demultiplexer gives: for VC-1, as in MP4, 7 bytes then the
 *  sequence and entry point headers; for WMV 9, the 4 bytes of the file.
 */

#include <gpac/filters.h>
#include <gpac/constants.h>
#include <string.h>

#include <libavcodec/avcodec.h>
#include <libavutil/log.h>

#ifdef __EMSCRIPTEN__
#include <emscripten/emscripten.h>
#else
#define EMSCRIPTEN_KEEPALIVE
#endif

/* times waiting for their picture, see out_time() */
#define MAX_TIMES 8

typedef struct
{
	GF_FilterPid *ipid, *opid;
	enum AVCodecID codec_id;
	AVCodecContext *dec;
	AVPacket *pkt;
	AVFrame *frame;
	u32 width, height;		   /* of the output */
	u32 src_width, src_height; /* said by the source */
	u8 *config;
	u32 config_size;
	u64 times[MAX_TIMES];
	u32 nb_times;
	Bool flushed;
	u32 nb_bad;
} GF_VC1DecCtx;

static enum AVCodecID codec_of(u32 codec)
{
	switch (codec)
	{
	case GF_CODECID_SMPTE_VC1: return AV_CODEC_ID_VC1;
	case GF_4CC('W', 'M', 'V', '3'): return AV_CODEC_ID_WMV3;
	default: return AV_CODEC_ID_NONE;
	}
}

static void vc1dec_close(GF_VC1DecCtx *ctx)
{
	avcodec_free_context(&ctx->dec);
	av_packet_free(&ctx->pkt);
	av_frame_free(&ctx->frame);
	ctx->nb_times = 0;
}

static GF_Err vc1dec_open(GF_VC1DecCtx *ctx)
{
	const AVCodec *codec = avcodec_find_decoder(ctx->codec_id);
	const u8 *cfg = ctx->config;
	u32 size = ctx->config_size, code = 0;
	vc1dec_close(ctx);
	ctx->dec = codec ? avcodec_alloc_context3(codec) : NULL;
	ctx->pkt = av_packet_alloc();
	ctx->frame = av_frame_alloc();
	if (!ctx->dec || !ctx->pkt || !ctx->frame)
		return codec ? GF_OUT_OF_MEM : GF_NOT_SUPPORTED;
	ctx->dec->thread_count = 1;
	ctx->dec->pkt_timebase = (AVRational){1, 1};
	ctx->dec->width = ctx->dec->coded_width = (int)ctx->src_width;
	ctx->dec->height = ctx->dec->coded_height = (int)ctx->src_height;
	if ((ctx->codec_id == AV_CODEC_ID_VC1) && (size > 7) && (cfg[0] || cfg[1] || (cfg[2] != 1)))
	{
		cfg += 7;
		size -= 7;
		/* GPAC cuts the start code of the sequence header it finds in a stream */
		if (cfg[0] == 0x0F)
			code = 3;
	}
	if (size)
	{
		ctx->dec->extradata = av_mallocz(code + size + AV_INPUT_BUFFER_PADDING_SIZE);
		if (!ctx->dec->extradata)
			return GF_OUT_OF_MEM;
		if (code)
			ctx->dec->extradata[2] = 1;
		memcpy(ctx->dec->extradata + code, cfg, size);
		ctx->dec->extradata_size = (int)(code + size);
	}
	if (avcodec_open2(ctx->dec, codec, NULL) < 0)
	{
		avcodec_free_context(&ctx->dec);
		return GF_NON_COMPLIANT_BITSTREAM;
	}
	return GF_OK;
}

static void vc1dec_set_size(GF_VC1DecCtx *ctx, u32 width, u32 height)
{
	if ((width == ctx->width) && (height == ctx->height))
		return;
	ctx->width = width;
	ctx->height = height;
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_WIDTH, &PROP_UINT(width));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_HEIGHT, &PROP_UINT(height));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_PIXFMT, &PROP_UINT(GF_PIXEL_YUV));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STRIDE, &PROP_UINT(width));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STRIDE_UV, &PROP_UINT((width + 1) / 2));
}

static GF_Err vc1dec_configure_pid(GF_Filter *filter, GF_FilterPid *pid, Bool is_remove)
{
	GF_VC1DecCtx *ctx = (GF_VC1DecCtx *)gf_filter_get_udta(filter);
	const GF_PropertyValue *p, *w, *h;
	const u8 *cfg = NULL;
	u32 size = 0;
	enum AVCodecID codec_id;

	if (is_remove)
	{
		if (ctx->opid)
			gf_filter_pid_remove(ctx->opid);
		ctx->opid = ctx->ipid = NULL;
		vc1dec_close(ctx);
		return GF_OK;
	}
	if (!gf_filter_pid_check_caps(pid))
		return GF_NOT_SUPPORTED;
	p = gf_filter_pid_get_property(pid, GF_PROP_PID_CODECID);
	codec_id = p ? codec_of(p->value.uint) : AV_CODEC_ID_NONE;
	if (codec_id == AV_CODEC_ID_NONE)
		return GF_NOT_SUPPORTED;

	w = gf_filter_pid_get_property(pid, GF_PROP_PID_WIDTH);
	h = gf_filter_pid_get_property(pid, GF_PROP_PID_HEIGHT);
	/* a transport stream says neither: a plausible size builds the graph, the first
	 * picture gives the right one */
	ctx->src_width = w ? w->value.uint : 0;
	ctx->src_height = h ? h->value.uint : 0;
	p = gf_filter_pid_get_property(pid, GF_PROP_PID_DECODER_CONFIG);
	if (p)
	{
		cfg = p->value.data.ptr;
		size = p->value.data.size;
	}
	ctx->ipid = pid;
	if (!ctx->dec || (codec_id != ctx->codec_id) || (size != ctx->config_size) || (size && memcmp(cfg, ctx->config, size)))
	{
		vc1dec_close(ctx);
		ctx->codec_id = codec_id;
		gf_free(ctx->config);
		ctx->config = NULL;
		ctx->config_size = 0;
		if (size)
		{
			ctx->config = (u8 *)gf_malloc(size);
			if (!ctx->config)
				return GF_OUT_OF_MEM;
			memcpy(ctx->config, cfg, size);
			ctx->config_size = size;
		}
	}
	ctx->flushed = GF_FALSE;
	gf_filter_pid_set_framing_mode(pid, GF_TRUE);
	if (!ctx->opid)
		ctx->opid = gf_filter_pid_new(filter);
	if (!ctx->opid)
		return GF_OUT_OF_MEM;
	gf_filter_pid_copy_properties(ctx->opid, pid);
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_STREAM_TYPE, &PROP_UINT(GF_STREAM_VISUAL));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_CODECID, &PROP_UINT(GF_CODECID_RAW));
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_UNFRAMED, NULL);
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_DECODER_CONFIG, NULL);
	gf_filter_pid_set_property(ctx->opid, GF_PROP_PID_BITRATE, NULL);
	ctx->width = 0;
	vc1dec_set_size(ctx, ctx->src_width ? ctx->src_width : 1280, ctx->src_height ? ctx->src_height : 720);
	return GF_OK;
}

static void put_plane(u8 **out, const u8 *row, int stride, u32 w, u32 h)
{
	for (; h; h--, row += stride, *out += w)
		memcpy(*out, row, w);
}

/* The time of the picture that leaves. ASF gives the times in the order the
 * pictures are decoded in, MP4 and transport streams with the picture that is
 * shown then: either way, pictures leave in the order of the times. */
static Bool out_time(GF_VC1DecCtx *ctx, u64 *time)
{
	const u32 delay = (ctx->dec->has_b_frames > 0) ? 1 : 0;
	/* those of pictures that never came */
	while (ctx->nb_times > delay + 1)
	{
		ctx->nb_times--;
		memmove(ctx->times, ctx->times + 1, ctx->nb_times * sizeof(ctx->times[0]));
	}
	if (!ctx->nb_times)
		return GF_FALSE;
	*time = ctx->times[0];
	ctx->nb_times--;
	memmove(ctx->times, ctx->times + 1, ctx->nb_times * sizeof(ctx->times[0]));
	return GF_TRUE;
}

static GF_Err vc1dec_send(GF_VC1DecCtx *ctx)
{
	const AVFrame *f = ctx->frame;
	const u32 w = (u32)f->width, h = (u32)f->height, cw = (w + 1) / 2, ch = (h + 1) / 2;
	GF_FilterPacket *dst;
	u64 time;
	u8 *out;
	if ((f->format != AV_PIX_FMT_YUV420P) || !w || !h || (f->linesize[0] < (int)w) || (f->linesize[1] < (int)cw))
		return GF_NOT_SUPPORTED;
	vc1dec_set_size(ctx, w, h);
	dst = gf_filter_pck_new_alloc(ctx->opid, w * h + 2 * cw * ch, &out);
	if (!dst)
		return GF_OUT_OF_MEM;
	put_plane(&out, f->data[0], f->linesize[0], w, h);
	put_plane(&out, f->data[1], f->linesize[1], cw, ch);
	put_plane(&out, f->data[2], f->linesize[2], cw, ch);
	if (out_time(ctx, &time))
	{
		gf_filter_pck_set_cts(dst, time);
		gf_filter_pck_set_dts(dst, time);
	}
	if (f->duration > 0)
		gf_filter_pck_set_duration(dst, (u32)f->duration);
	if (f->flags & AV_FRAME_FLAG_INTERLACED)
		gf_filter_pck_set_interlaced(dst, (f->flags & AV_FRAME_FLAG_TOP_FIELD_FIRST) ? 1 : 2);
	gf_filter_pck_set_sap(dst, GF_FILTER_SAP_1);
	return gf_filter_pck_send(dst);
}

/* Every picture that is ready. */
static GF_Err vc1dec_receive(GF_VC1DecCtx *ctx)
{
	GF_Err e = GF_OK;
	while (!e && (avcodec_receive_frame(ctx->dec, ctx->frame) >= 0))
	{
		e = vc1dec_send(ctx);
		av_frame_unref(ctx->frame);
	}
	return e;
}

static GF_Err vc1dec_process(GF_Filter *filter)
{
	GF_VC1DecCtx *ctx = (GF_VC1DecCtx *)gf_filter_get_udta(filter);
	GF_FilterPacket *pck;
	const u8 *data;
	u32 size, i;
	u64 cts;
	GF_Err e;

	if (!ctx->ipid)
		return GF_OK;
	pck = gf_filter_pid_get_packet(ctx->ipid);
	if (!pck)
	{
		if (!gf_filter_pid_is_eos(ctx->ipid))
			return GF_OK;
		if (!ctx->flushed && ctx->dec)
		{
			avcodec_send_packet(ctx->dec, NULL);
			vc1dec_receive(ctx);
			/* ready for another sequence, after a seek */
			avcodec_flush_buffers(ctx->dec);
			ctx->nb_times = 0;
			if (ctx->nb_bad)
				GF_LOG(GF_LOG_WARNING, GF_LOG_CODEC, ("[VC1Dec] %u damaged pictures\n", ctx->nb_bad));
			ctx->nb_bad = 0;
		}
		ctx->flushed = GF_TRUE;
		gf_filter_pid_set_eos(ctx->opid);
		return GF_EOS;
	}
	ctx->flushed = GF_FALSE;
	data = gf_filter_pck_get_data(pck, &size);
	if (!data || !size)
	{
		gf_filter_pid_drop_packet(ctx->ipid);
		return GF_OK;
	}
	/* opened here: the headers may come after the pid */
	if (!ctx->dec)
	{
		e = vc1dec_open(ctx);
		if (e)
		{
			gf_filter_pid_drop_packet(ctx->ipid);
			ctx->nb_bad++;
			return e;
		}
	}
	if (av_new_packet(ctx->pkt, (int)size) < 0)
		return GF_OUT_OF_MEM;
	memcpy(ctx->pkt->data, data, size);
	cts = gf_filter_pck_get_cts(pck);
	ctx->pkt->duration = gf_filter_pck_get_duration(pck);
	if ((cts != GF_FILTER_NO_TS) && (ctx->nb_times < MAX_TIMES))
	{
		for (i = ctx->nb_times; i && (ctx->times[i - 1] > cts); i--)
			ctx->times[i] = ctx->times[i - 1];
		ctx->times[i] = cts;
		ctx->nb_times++;
	}
	gf_filter_pid_drop_packet(ctx->ipid);
	/* the pictures are all taken after each packet: the decoder is never full */
	if (avcodec_send_packet(ctx->dec, ctx->pkt) < 0)
		ctx->nb_bad++;
	av_packet_unref(ctx->pkt);
	return vc1dec_receive(ctx);
}

static GF_Err vc1dec_initialize(GF_Filter *filter)
{
	av_log_set_level(AV_LOG_QUIET);
	return GF_OK;
}

static void vc1dec_finalize(GF_Filter *filter)
{
	GF_VC1DecCtx *ctx = (GF_VC1DecCtx *)gf_filter_get_udta(filter);
	vc1dec_close(ctx);
	gf_free(ctx->config);
}

static const GF_FilterCapability VC1DecCaps[] = {
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_CODECID_SMPTE_VC1),
	CAP_UINT(GF_CAPS_INPUT, GF_PROP_PID_CODECID, GF_4CC('W', 'M', 'V', '3')),
	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_STREAM_TYPE, GF_STREAM_VISUAL),
	CAP_UINT(GF_CAPS_OUTPUT, GF_PROP_PID_CODECID, GF_CODECID_RAW),
};

GF_FilterRegister VC1DecRegister = {
	.name = "vc1dec",
	GF_FS_SET_DESCRIPTION("VC-1 and WMV 9 decoder")
	GF_FS_SET_HELP("This filter decodes VC-1 and Windows Media Video 9 with the decoders of FFmpeg, all profiles, progressive or interlaced.")
	.private_size = sizeof(GF_VC1DecCtx),
	SETCAPS(VC1DecCaps),
	.initialize = vc1dec_initialize,
	.finalize = vc1dec_finalize,
	.configure_pid = vc1dec_configure_pid,
	.process = vc1dec_process,
};

const GF_FilterRegister *EMSCRIPTEN_KEEPALIVE vc1dec_register(GF_FilterSession *session)
{
	return &VC1DecRegister;
}

#include "filter_register.h"
__attribute__((constructor))
void register_vc1dec(void) {
	gf_filter_auto_register("vc1dec", vc1dec_register);
}
