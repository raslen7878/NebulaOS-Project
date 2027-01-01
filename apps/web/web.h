#ifndef NEBULA_WEB_H
#define NEBULA_WEB_H

/* Shows a page full screen until q is pressed or a link is chosen with 1-9.
 * Returns 1 and fills `link` (256 bytes) for a link, else 0. */
int web_view(const char *html, const char *url, char *link);

#endif
