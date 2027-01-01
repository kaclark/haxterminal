#pragma once
#include <stdbool.h>

// Only the listener runs in the terminal process. Both clients work without GTK.
bool agent_start(const char *session);
void agent_stop(void);
int agent_client(int argc, char **argv, bool mcp);
