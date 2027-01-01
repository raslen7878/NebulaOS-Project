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
/* <input>: store what was typed, then run its input and change handlers */
void js_set_value(const char *tag, const char *value);
void js_change(const char *tag);

/* the decoded value of an attribute into v; 0 (and "") if it has none */
int html_attr(const char *tag, const char *name, char *v, int max);

/* the '>' that closes the tag starting at s (quotes are skipped), or the end */
const char *html_tag_end(const char *s);

#endif
