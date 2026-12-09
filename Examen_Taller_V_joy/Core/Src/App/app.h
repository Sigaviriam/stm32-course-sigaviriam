
#ifndef APP_H
#define APP_H

/* La aplicación implementa la inicialización y el servicio periódico que invoca main.c. */
/* Se ejecuta una vez después de preparar el reloj del sistema y el heartbeat compartido. */
void app_init(void);

/* Se llama en cada iteración del bucle principal para procesar el trabajo de la aplicación. */
void app_loop(void);

#endif
