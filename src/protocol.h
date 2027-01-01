#pragma once
#include <json-glib/json-glib.h>
#include <stdbool.h>
#include <sys/un.h>

#define REQUEST_MAX (256u * 1024)
#define RESPONSE_MAX (32u * 1024 * 1024)
#define WAIT_MAX 120000

typedef struct {
    const char *name;
    GType type;
    bool optional;
} Field;

typedef struct {
    const char *name, *description;
    bool target;
    Field fields[3];
} Operation;

extern const Operation operations[];
const Operation *operation(const char *name);
bool endpoint(const char *session, struct sockaddr_un *addr);
int control_socket(bool nonblocking);
int accept_control(int listener);
bool same_user(int fd);
char *serialize(JsonObject *object);
JsonObject *parse_object(const char *line);
JsonObject *reply(const char *error);
const char *validate(JsonObject *request);
