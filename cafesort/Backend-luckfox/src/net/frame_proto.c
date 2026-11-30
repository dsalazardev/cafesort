#include "net/frame_proto.h"

#include <string.h>

uint32_t frame_read_be32(const uint8_t *data)
{
    return ((uint32_t)data[0] << 24) |
           ((uint32_t)data[1] << 16) |
           ((uint32_t)data[2] << 8) |
           (uint32_t)data[3];
}

uint64_t frame_read_be64(const uint8_t *data)
{
    return ((uint64_t)data[0] << 56) |
           ((uint64_t)data[1] << 48) |
           ((uint64_t)data[2] << 40) |
           ((uint64_t)data[3] << 32) |
           ((uint64_t)data[4] << 24) |
           ((uint64_t)data[5] << 16) |
           ((uint64_t)data[6] << 8) |
           (uint64_t)data[7];
}

void frame_write_be32(uint8_t *data, uint32_t value)
{
    data[0] = (uint8_t)(value >> 24);
    data[1] = (uint8_t)(value >> 16);
    data[2] = (uint8_t)(value >> 8);
    data[3] = (uint8_t)value;
}

void frame_write_be64(uint8_t *data, uint64_t value)
{
    data[0] = (uint8_t)(value >> 56);
    data[1] = (uint8_t)(value >> 48);
    data[2] = (uint8_t)(value >> 40);
    data[3] = (uint8_t)(value >> 32);
    data[4] = (uint8_t)(value >> 24);
    data[5] = (uint8_t)(value >> 16);
    data[6] = (uint8_t)(value >> 8);
    data[7] = (uint8_t)value;
}

void frame_parser_init(frame_parser_t *parser, uint8_t *jpeg, size_t jpeg_cap)
{
    if (parser == NULL) {
        return;
    }
    memset(parser, 0, sizeof(*parser));
    parser->jpeg = jpeg;
    parser->jpeg_cap = jpeg_cap;
    parser->state = FRAME_STATE_LENGTH;
}

void frame_parser_reset(frame_parser_t *parser)
{
    if (parser == NULL) {
        return;
    }
    parser->state = FRAME_STATE_LENGTH;
    parser->len_used = 0;
    parser->length = 0;
    parser->meta_used = 0;
    parser->jpeg_used = 0;
}

int frame_parser_started(const frame_parser_t *parser)
{
    if (parser == NULL) {
        return 0;
    }
    return parser->state != FRAME_STATE_LENGTH || parser->len_used != 0;
}

static frame_result_t finish_frame(frame_parser_t *parser, frame_view_t *view)
{
    if (view == NULL) {
        return FRAME_ERR_STATE;
    }
    view->frame_id = frame_read_be64(&parser->meta[1]);
    view->ts_ms = frame_read_be64(&parser->meta[9]);
    view->jpeg = parser->jpeg;
    view->jpeg_len = parser->length - FRAME_POST_LENGTH;
    parser->state = FRAME_STATE_DONE;
    return FRAME_OK;
}

frame_result_t frame_parser_feed(frame_parser_t *parser,
                                 const uint8_t *data, size_t len,
                                 size_t *used, frame_view_t *view)
{
    size_t pos = 0;

    if (used != NULL) {
        *used = 0;
    }
    if (parser == NULL || (data == NULL && len != 0)) {
        return FRAME_ERR_STATE;
    }
    if (parser->state == FRAME_STATE_DONE) {
        return FRAME_ERR_STATE;
    }

    while (pos < len) {
        if (parser->state == FRAME_STATE_LENGTH) {
            while (parser->len_used < sizeof(parser->len_buf) && pos < len) {
                parser->len_buf[parser->len_used++] = data[pos++];
            }
            if (parser->len_used < sizeof(parser->len_buf)) {
                break;
            }
            parser->length = frame_read_be32(parser->len_buf);
            if (parser->length < FRAME_POST_LENGTH ||
                parser->length > FRAME_LENGTH_MAX) {
                parser->state = FRAME_STATE_DONE;
                if (used != NULL) *used = pos;
                return FRAME_ERR_LENGTH;
            }
            parser->state = FRAME_STATE_META;
            parser->meta_used = 0;
        } else if (parser->state == FRAME_STATE_META) {
            while (parser->meta_used < FRAME_POST_LENGTH && pos < len) {
                parser->meta[parser->meta_used++] = data[pos++];
            }
            if (parser->meta_used < FRAME_POST_LENGTH) {
                break;
            }
            if (parser->meta[0] != FRAME_VERSION) {
                parser->state = FRAME_STATE_DONE;
                if (used != NULL) *used = pos;
                return FRAME_ERR_VERSION;
            }
            if (parser->length - FRAME_POST_LENGTH > parser->jpeg_cap) {
                parser->state = FRAME_STATE_DONE;
                if (used != NULL) *used = pos;
                return FRAME_ERR_CAPACITY;
            }
            parser->state = FRAME_STATE_JPEG;
            parser->jpeg_used = 0;
            if (parser->length == FRAME_POST_LENGTH) {
                if (used != NULL) *used = pos;
                return finish_frame(parser, view);
            }
        } else if (parser->state == FRAME_STATE_JPEG) {
            const size_t need = parser->length - FRAME_POST_LENGTH;
            while (parser->jpeg_used < need && pos < len) {
                parser->jpeg[parser->jpeg_used++] = data[pos++];
            }
            if (parser->jpeg_used < need) {
                break;
            }
            if (used != NULL) *used = pos;
            return finish_frame(parser, view);
        } else {
            break;
        }
    }

    if (used != NULL) *used = pos;
    return FRAME_NEED_MORE;
}
