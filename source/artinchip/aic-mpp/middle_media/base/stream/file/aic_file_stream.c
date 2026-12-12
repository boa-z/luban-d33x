/*
 * Copyright (C) 2020-2026 ArtInChip Technology Co. Ltd
 *
 * SPDX-License-Identifier: Apache-2.0
 *
 *  author: <jun.ma@artinchip.com>
 *  Desc: aic_file_stream
 */

/*why the macro definition is placed here:
after the header file ,the complier error*/

#define _LARGEFILE64_SOURCE

#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <stdlib.h>
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/types.h>
#include <sys/stat.h>

#include "mpp_mem.h"
#include "mpp_log.h"
#include "aic_stream.h"
#include "aic_file_stream.h"

/*
 * Hand dirty data to the block layer in chunks of this size, rather than
 * letting the flusher accumulate a far larger burst that grabs the storage and
 * DDR bandwidth all at once.
 */
#define FILE_STREAM_SYNC_GRANULE	(32 * 1024)

struct aic_file_stream{
	struct aic_stream base;
	s32 fd;
	s64 file_size;
	s64 file_pos;
	s64 sync_pos;	/* writeback below this offset has been queued */

	unsigned char *buf;
	int buf_len;
	unsigned char *buf_ptr;
	unsigned char *buf_end;
	unsigned char *buf_ptr_max;
	int valid_len;
	int write_flag;
};

static int fill_buf(struct aic_file_stream *file_stream)
{
	int read_len = read(file_stream->fd, file_stream->buf, file_stream->buf_len);
	if (read_len <= 0)
		return read_len;

	file_stream->buf_ptr = file_stream->buf;
	file_stream->valid_len = read_len;
	return read_len;
}

static s64 file_stream_read(struct aic_stream *stream, void *buf, s64 len)
{
	s64 ret;
	struct aic_file_stream *file_stream = (struct aic_file_stream *)stream;
	s64 read_len = file_stream->valid_len >= len ? len : file_stream->valid_len;
	s64 left = len;
	unsigned char* dst_buf = buf;

	memcpy(dst_buf, file_stream->buf_ptr, read_len);
	file_stream->buf_ptr += read_len;
	file_stream->valid_len -= read_len;
	file_stream->file_pos += read_len;
	dst_buf += read_len;
	left -= read_len;

	while (left > 0) {
		ret = fill_buf(file_stream);
		if (ret == 0) {
			return len - left;
		} else if (ret < 0) {
			return ret;
		}

		read_len = file_stream->valid_len >= left ? left : file_stream->valid_len;
		memcpy(dst_buf, file_stream->buf_ptr, read_len);
		file_stream->buf_ptr += read_len;
		file_stream->valid_len -= read_len;
		file_stream->file_pos += read_len;
		dst_buf += read_len;
		left -= read_len;
	}
	//unsigned char* ptr = buf;
	//logi("buf: %x, buf_ptr: %x", ptr[0], file_stream->buf_ptr[0]);

	return len;
}

static int file_stream_flush_buf(struct aic_file_stream *file_stream)
{
	ssize_t off = 0;

	while (off < file_stream->buf_len) {
		ssize_t n = write(file_stream->fd,
				  file_stream->buf + off,
				  file_stream->buf_len - off);

		if (n <= 0) {
			loge("write file failed: %zd", n);
			return -1;
		}
		off += n;
		file_stream->file_pos += n;
	}

	if (file_stream->file_pos - file_stream->sync_pos >=
	    FILE_STREAM_SYNC_GRANULE) {
		sync_file_range(file_stream->fd,
				file_stream->sync_pos,
				file_stream->file_pos - file_stream->sync_pos,
				SYNC_FILE_RANGE_WRITE);
		file_stream->sync_pos = file_stream->file_pos;
	}

	logd("file_pos:%ld", file_stream->file_pos);
	file_stream->buf_ptr = file_stream->buf;

	return 0;
}

static s64 file_stream_write(struct aic_stream *stream, void *buf, s64 len)
{
	int size = 0;
	s64 total = len;
	struct aic_file_stream *file_stream = (struct aic_file_stream *)stream;

	if (!file_stream->write_flag) {
		loge("not support write");
		return -1;
	}
	while (len > 0) {
		size = (file_stream->buf_end - file_stream->buf_ptr > len)?len:(file_stream->buf_end - file_stream->buf_ptr);
		memcpy(file_stream->buf_ptr,buf,size);
		logd("buf_end:%p,buf_ptr:%p,buf:%p",file_stream->buf_end ,file_stream->buf_ptr,file_stream->buf);
		file_stream->buf_ptr += size;
		if (file_stream->buf_ptr >= file_stream->buf_end) {
			if (file_stream_flush_buf(file_stream))
				return -1;
		}
		len -= size;
		buf += size;
	}
	return total;
}

static s64 file_stream_tell(struct aic_stream *stream)
{
	struct aic_file_stream *file_stream = (struct aic_file_stream *)stream;

	return (file_stream->write_flag)?(file_stream->file_pos + file_stream->buf_ptr - file_stream->buf):(file_stream->file_pos);
}

static s32 file_stream_close(struct aic_stream *stream)
{
	struct aic_file_stream *file_stream = (struct aic_file_stream *)stream;
	s32 ret = 0;

	if (!file_stream) {
		return -1;
	}
	if(file_stream->write_flag && (file_stream->buf_ptr - file_stream->buf > 0)) {
		ssize_t left = file_stream->buf_ptr - file_stream->buf;
		ssize_t n;

		logd("leave len:%d",(int)left);
		n = write(file_stream->fd, file_stream->buf, left);
		if (n > 0)
			file_stream->file_pos += n;
		if (n != left)
			ret = -1;
		/* the file is finished -- hand over whatever is still pending */
		if (file_stream->file_pos > file_stream->sync_pos)
			sync_file_range(file_stream->fd,
					file_stream->sync_pos,
					file_stream->file_pos - file_stream->sync_pos,
					SYNC_FILE_RANGE_WRITE);
	}
	/* Flush the file data to the medium, otherwise a reset after this call
	 * can leave the filesystem with a half-written segment.
	 */
	if (file_stream->write_flag && fdatasync(file_stream->fd) != 0) {
		loge("fdatasync failed: %s", strerror(errno));
		ret = -1;
	}
	logd("file_stream_close");
	close(file_stream->fd);
	mpp_free(file_stream->buf);
	mpp_free(file_stream);
	return ret;
}

static s64 file_stream_seek(struct aic_stream *stream, s64 offset, s32 whence)
{
	struct aic_file_stream *file_stream = (struct aic_file_stream *)stream;
	int64_t offset_to_cur_file_pos;
	if(file_stream->write_flag) {
		if (whence == SEEK_CUR) {
 			int64_t cur_file_pos = file_stream->file_pos + (file_stream->buf_ptr - file_stream->buf);
			if (offset == 0)
				return cur_file_pos;
			if (offset > INT64_MAX - cur_file_pos)
				return -1;
			offset += cur_file_pos;
		}
		offset_to_cur_file_pos = offset - file_stream->file_pos;
		file_stream->buf_ptr_max = (file_stream->buf_ptr_max>file_stream->buf_ptr)?(file_stream->buf_ptr_max):(file_stream->buf_ptr);
		if (offset_to_cur_file_pos >= 0 && offset_to_cur_file_pos <= file_stream->buf_ptr_max - file_stream->buf) {
			file_stream->buf_ptr = file_stream->buf + offset_to_cur_file_pos;
		} else {
			write(file_stream->fd, file_stream->buf, file_stream->buf_ptr - file_stream->buf);
			if (lseek64(file_stream->fd, offset, SEEK_SET) < 0) {
				return -1;
			}
			file_stream->buf_ptr = file_stream->buf_ptr_max = file_stream->buf;
			file_stream->file_pos = offset;
			/* what was just flushed is behind us now; at most one buffer's
			 * worth, so let the flusher deal with it */
			file_stream->sync_pos = offset;
		}
		return offset;
	}

	if (whence == SEEK_CUR) {
		if (file_stream->valid_len >= offset) {
			file_stream->file_pos += offset;
			file_stream->buf_ptr += offset;
			file_stream->valid_len -= offset;
		} else {
			file_stream->file_pos = lseek64(file_stream->fd,
				offset - file_stream->valid_len, whence);
			file_stream->buf_ptr = file_stream->buf;
			file_stream->valid_len = 0;
		}
	} else {
		file_stream->buf_ptr = file_stream->buf;
		file_stream->valid_len = 0;
		file_stream->file_pos = lseek64(file_stream->fd, offset, whence);
	}

	return file_stream->file_pos;
}

static s64 file_stream_size(struct aic_stream *stream)
{
	struct aic_file_stream *file_stream = (struct aic_file_stream *)stream;
	return file_stream->file_size;
}

s32 file_stream_open(const char* uri,struct aic_stream **stream, int flags)
{
	s32 ret = 0;

	struct aic_file_stream *file_stream = (struct aic_file_stream *)mpp_alloc(sizeof(struct aic_file_stream));
	if (file_stream == NULL) {
		loge("mpp_alloc aic_stream ailed!!!!!\n");
		ret = -1;
		goto exit;
	}

	memset(file_stream,0x00,sizeof(struct aic_file_stream));

	file_stream->fd = open(uri, flags|O_LARGEFILE);
	if (file_stream->fd < 0) {
		loge("open uri:%s failed!!!!!\n",uri);
		ret = -2;
		goto exit;
	}

	if (flags & O_WRONLY || flags & O_RDWR) {
		file_stream->write_flag = 1;
	}

	file_stream->buf_len = 32*1024;
	file_stream->buf = (unsigned char*)mpp_alloc(file_stream->buf_len);
	if (file_stream->buf == NULL) {
		loge("alloc buf failed");
		ret = -1;
		goto exit;
	}
	file_stream->buf_ptr = file_stream->buf_ptr_max = file_stream->buf;

	file_stream->valid_len = 0;
	file_stream->file_pos = 0;
	file_stream->buf_end = file_stream->buf + file_stream->buf_len;

	file_stream->file_size = lseek64(file_stream->fd, 0, SEEK_END);
	lseek64(file_stream->fd, 0, SEEK_SET);

	file_stream->base.read =  file_stream_read;
	file_stream->base.write =  file_stream_write;
	file_stream->base.close = file_stream_close;
	file_stream->base.seek = file_stream_seek;
	file_stream->base.size =  file_stream_size;
	file_stream->base.tell = file_stream_tell;
	*stream = &file_stream->base;
	return ret;

exit:
	if (file_stream != NULL) {
		if (file_stream->fd)
			close(file_stream->fd);
		mpp_free(file_stream);
	}

	*stream = NULL;
	return ret;
}
