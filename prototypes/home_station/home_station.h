/* home_station.h -- home station interface */
#ifndef HOME_STATION_H
#define HOME_STATION_H

#ifdef __cplusplus
extern "C" {
#endif

void        home_station_menu(void);        /* runs the home station screens */
void        home_station_shutdown(void);    /* closes the serial port        */
const char *home_station_link_text(void);   /* "DEBUG" / "RS-232" / "CLOSED" */

#ifdef __cplusplus
}
#endif
#endif 