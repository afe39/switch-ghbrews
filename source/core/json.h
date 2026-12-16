#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { JSON_NULL, JSON_BOOL, JSON_NUMBER, JSON_STRING, JSON_ARRAY, JSON_OBJECT } json_type;

typedef struct json {
    json_type type;
    char *key;            /* key, if it is an object member */
    char *str;            /* value, if JSON_STRING */
    double num;           /* value, if JSON_NUMBER / JSON_BOOL */
    struct json *child;   /* first element, if array/object */
    struct json *next;    /* next sibling */
} json;

json *json_parse(const char *text);
void json_free(json *j);

json *json_get(const json *obj, const char *key);
const char *json_str(const json *obj, const char *key); /* "" if missing */
double json_num(const json *obj, const char *key);
int json_bool(const json *obj, const char *key);
int json_count(const json *arr);

/* writes s as a quoted, escaped JSON string */
#include <stdio.h>
void json_write_str(FILE *f, const char *s);

#ifdef __cplusplus
}
#endif
