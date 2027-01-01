#ifndef NEBULA_WEB_JS_H
#define NEBULA_WEB_JS_H

/* Opens a page: runs its scripts (document.write output takes their place)
 * and keeps the JavaScript heap alive for clicks. Returns the page to draw,
 * which js_click() changes in place. A page without JavaScript is returned
 * unchanged. Call js_close() when done with the page. */
const char *js_open(const char *html);
void js_close(void);

/* tag points at the '<' of an opening tag of the page */
int js_clickable(const char *tag);
void js_click(const char *tag);

/* the '>' that closes the tag starting at s (quotes are skipped), or the end */
const char *html_tag_end(const char *s);

#endif
