#pragma once

#include <gui/widget.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct QrLinkView QrLinkView;

QrLinkView* qr_link_view_alloc(Widget* parent);

void qr_link_view_free(QrLinkView* instance);

Widget* qr_link_view_get_base(QrLinkView* instance);

void qr_link_view_set_title(QrLinkView* instance, const char* title);

void qr_link_view_set_text(QrLinkView* instance, const char* text);

void qr_link_view_set_url(QrLinkView* instance, const char* url);

void qr_link_view_set_qr_url(QrLinkView* instance, const char* url);

#ifdef __cplusplus
}
#endif
