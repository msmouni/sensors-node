#ifndef SENSORS_WEB_H
#define SENSORS_WEB_H

#include <stdbool.h>

/* Serve the settings page on port 80, on all networks. It asks for a login: the user is "admin",
 * and the password the administration password of the settings. */
void web_start(void);

/* Whether there was a request with a valid login in the last 2 minutes */
bool web_is_in_use(void);

#endif /* SENSORS_WEB_H */
