/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: aic_parser
 */

#ifndef __AIC_PARSER_H__
#define __AIC_PARSER_H__

#include "mpp_dec_type.h"
#include "aic_audio_decoder.h"
#include "aic_stream.h"
#include "aic_middle_media_common.h"

#ifdef __cplusplus
extern "C" {
#endif /* __cplusplus */

enum parse_status {
	PARSER_ERROR = -1,
	PARSER_OK = 0,
	PARSER_EOS = 1,
	PARSER_NOMEM = 2,
	PARSER_NODATA = 3,
	PARSER_INVALIDDATA = 4,
	PARSER_INVALIDPARAM = 5,
};

enum parse_command {
	PARSER_VIDEO_SKIP_PACKET = 0,
	PARSER_AUDIO_SKIP_PACKET = 1,
};

#define PACKET_EOS PACKET_FLAG_EOS
#define PACKET_EXTRA_DATA PACKET_FLAG_EXTRA_DATA
#define PACKET_SOS PACKET_FLAG_SOS
#define PACKET_KEY PACKET_FLAG_KEY

#define aic_parser_stream_type aic_stream_type

#define aic_parser_packet  aic_av_packet

#define aic_parser_video_stream  aic_av_video_stream

#define aic_parser_audio_stream  aic_av_audio_stream

#define aic_parser_av_media_info  aic_av_media_info

struct aic_parser {
	/* destroy the parser*/
	s32 (*destroy)(struct aic_parser *parser);

	/**
	 * peek - get the next packet infomation from parser
	 *
	 * return: enum parse_status
	 */
	s32 (*peek)(struct aic_parser *parser, struct aic_parser_packet *packet); /*just see packet info*/

	/* read the packet data */
	s32 (*read)(struct aic_parser *parser, struct aic_parser_packet *packet); /* */

	/* control the parser */
	s32 (*control)(struct aic_parser *parser, enum parse_command cmd, void *params);

	/* get media info of audio and video */
	s32 (*get_media_info)(struct aic_parser *parser, struct aic_parser_av_media_info *info);

	/* seek */
	s32 (*seek)(struct aic_parser *parser, s64 time); //unit:us

	/* init, parse file header */
	s32 (*init)(struct aic_parser *parser);

	/*
	 * show_info - dump the file-header key info (optional, may be NULL).
	 * A parser that keeps extra header details in its private context can
	 * implement this to print them; otherwise the caller falls back to the
	 * generic printer aic_parser_show_info_default() based on get_media_info.
	 */
	s32 (*show_info)(struct aic_parser *parser);
};

#define aic_parser_destroy(parser)														\
	do {																				\
		if (parser) {																	\
			((struct aic_parser*)parser)->destroy(parser);								\
		}																				\
	} while(0)

#define aic_parser_peek(parser, packet)													\
	({																					\
		s32 _ret = -1;																	\
		if (parser) {																	\
			_ret = ((struct aic_parser*)parser)->peek(parser,packet);					\
		}																				\
		_ret;																			\
	})

#define aic_parser_read(parser, packet)													\
	({																					\
		s32 _ret = -1;																	\
		if (parser) {																	\
			_ret = ((struct aic_parser*)parser)->read(parser,packet);					\
		}																				\
		_ret;																			\
	})

#define aic_parser_control(parser, cmd, params)											\
		do {																			\
			if (parser && ((struct aic_parser*)parser)->control) { 						\
				((struct aic_parser*)parser)->control(parser, cmd, params);				\
			} 																			\
		} while(0)

#define aic_parser_seek(parser, time)													\
	({																					\
		s32 _ret = -1;																	\
		if (parser) {																	\
			_ret = ((struct aic_parser*)parser)->seek(parser,time);						\
		}																				\
		_ret;																			\
	})

#define aic_parser_get_media_info(parser, media_info)									\
	({																					\
		s32 _ret = -1;																	\
		if (parser) {																	\
			_ret = ((struct aic_parser*)parser)->get_media_info(parser, media_info);	\
		}																				\
		_ret;																			\
	})

#define aic_parser_init(parser)															\
	({																					\
		s32 _ret = -1;																	\
		if (parser) {																	\
			_ret = ((struct aic_parser*)parser)->init(parser);							\
		}																				\
		_ret;																			\
	})

s32 aic_parser_create(unsigned char *uri, struct aic_parser **parser);

/* generic show_info fallback: prints media info gathered via get_media_info() */
s32 aic_parser_show_info_default(struct aic_parser *parser);

/*
 * Helper for show_info(): format a microsecond duration as HH:MM:SS.
 * Expands to the three int arguments that feed a "%02d:%02d:%02d" printf
 * conversion, e.g.
 *	printf("Duration : %02d:%02d:%02d\n", AIC_DURATION_HMS(dur_us));
 */
#define AIC_DURATION_HMS(us)								\
	(int)(((int64_t)(us)) / 1000000 / 3600),					\
	(int)((((int64_t)(us)) / 1000000 % 3600) / 60),			\
	(int)(((int64_t)(us)) / 1000000 % 60)

/*
 * Dump file-header key info. Use the parser's own show_info() if provided,
 * otherwise fall back to the generic printer aic_parser_show_info_default().
 */
#define aic_parser_show_info(parser)															\
		do {																				\
			if (parser) {																		\
				if (((struct aic_parser*)parser)->show_info)										\
					((struct aic_parser*)parser)->show_info(parser);									\
				else																			\
					aic_parser_show_info_default(parser);											\
			}																					\
		} while(0)

#ifdef __cplusplus
}
#endif /* End of #ifdef __cplusplus */
#endif
