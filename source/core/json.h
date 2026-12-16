#pragma once
#ifdef __cplusplus
extern "C" {
#endif

typedef enum { JSON_NULL, JSON_BOOL, JSON_NUMBER, JSON_STRING, JSON_ARRAY, JSON_OBJECT } json_type;

typedef struct json {
    json_type type;
    char *key;            /* chiave se è membro di un oggetto */
    char *str;            /* valore se JSON_STRING */
    double num;           /* valore se JSON_NUMBER / JSON_BOOL */
    struct json *child;   /* primo elemento se array/oggetto */
    struct json *next;    /* fratello successivo */
} json;

json *json_parse(const char *text);
void json_free(json *j);

json *json_get(const json *obj, const char *key);
const char *json_str(const json *obj, const char *key); /* "" se assente */
double json_num(const json *obj, const char *key);
int json_bool(const json *obj, const char *key);
int json_count(const json *arr);

/* scrive s come stringa JSON quotata ed escapata */
#include <stdio.h>
void json_write_str(FILE *f, const char *s);

#ifdef __cplusplus
}
#endif
