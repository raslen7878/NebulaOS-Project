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
int js_click(const char *tag);          /* 0 if the handler cancelled */
/* run an <input> or <textarea>'s input and change handlers */
void js_change(const char *tag);
/* the value of a form field */
void js_field(const char *tag, char *v, int max);
void js_set_field(const char *tag, const char *value);
const char *js_form_of(const char *tag);
int js_submit(const char *form, char *url, int max);   /* 1: open url */
int js_key(const char *id, char key);   /* keydown and keyup */
int js_tick(void);                      /* timers; 1 if the page changed */
/* tags move when the page changes: keep an id (64 bytes), then look it up */
void js_id(const char *tag, char *id);
const char *js_find(const char *id);

/* the decoded value of an attribute into v; 0 (and "") if it has none */
int html_attr(const char *tag, const char *name, char *v, int max);

/* the '>' that closes the tag starting at s (quotes are skipped), or the end */
const char *html_tag_end(const char *s);

#endif
