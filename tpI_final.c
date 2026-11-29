//https://github.com/LucioPons/tpi-bot-telegram-c
#include <curl/curl.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ARCHIVO_REGISTRO "registro_bot.txt"

/* Buffer dinamico para acumular la respuesta HTTP de libcurl */
typedef struct {
  char *datos;
  size_t tam;
} BufferRespuesta;

/* Callback que invoca libcurl cada vez que llegan bytes de la red */
static size_t escribir_respuesta(void *contenido, size_t tam_elem, size_t nmemb, void *userp) {
  size_t total = tam_elem * nmemb;
  BufferRespuesta *buf = (BufferRespuesta *)userp;

  char *nuevo = realloc(buf->datos, buf->tam + total + 1);
  if (nuevo == NULL) {
    return 0;
  }

  buf->datos = nuevo;
  memcpy(buf->datos + buf->tam, contenido, total);
  buf->tam += total;
  buf->datos[buf->tam] = '\0';

  return total;
}

/* Realiza una peticion HTTP GET y devuelve 1 si tuvo exito */
static int peticion_get(const char *url, BufferRespuesta *salida) {
  CURL *curl = curl_easy_init();
  if (curl == NULL || salida == NULL) {
    return 0;
  }
  curl_easy_setopt(curl, CURLOPT_CAINFO, "ca-bundle.crt");
  salida->datos = malloc(1);
  if (salida->datos == NULL) {
    curl_easy_cleanup(curl);
    return 0;
  }
  salida->datos[0] = '\0';
  salida->tam = 0;

  curl_easy_setopt(curl, CURLOPT_URL, url);
  curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, escribir_respuesta);
  curl_easy_setopt(curl, CURLOPT_WRITEDATA, (void *)salida);
  curl_easy_setopt(curl, CURLOPT_TIMEOUT, 15L);

  CURLcode res = curl_easy_perform(curl);
  long codigo_http = 0;
  curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &codigo_http);

  curl_easy_cleanup(curl);
  if (res != CURLE_OK) {
  fprintf(stderr, "Error libcurl: %s (HTTP %ld)\n", curl_easy_strerror(res), codigo_http);
}

  if (res != CURLE_OK || codigo_http < 200 || codigo_http >= 300) {
    if (res == CURLE_OK && codigo_http != 0) {
      fprintf(stderr, "Error HTTP %ld en peticion GET.\n", codigo_http);
    }
    free(salida->datos);
    salida->datos = NULL;
    salida->tam = 0;
    return 0;
  }

  return 1;
}

/* Codifica un texto para enviarlo de forma segura dentro de una URL */
static void codificar_url(const char *origen, char *destino, size_t tam_destino) {
  size_t j = 0;
  for (size_t i = 0; origen[i] != '\0' && j + 1 < tam_destino; i++) {
    unsigned char c = (unsigned char)origen[i];
    if (isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
      destino[j++] = (char)c;
    } else if (c == ' ') {
      if (j + 3 >= tam_destino) {
        break;
      }
      destino[j++] = '%';
      destino[j++] = '2';
      destino[j++] = '0';
    } else {
      if (j + 4 >= tam_destino) {
        break;
      }
      snprintf(destino + j, tam_destino - j, "%%%02X", (unsigned int)c);
      j += 3;
    }
  }
  destino[j] = '\0';
}

/* Convierte una cadena a minusculas en un buffer nuevo para buscar palabras clave */
static void a_minusculas(const char *origen, char *destino, size_t tam_destino) {
  size_t i = 0;
  for (; origen[i] != '\0' && i + 1 < tam_destino; i++) {
    destino[i] = (char)tolower((unsigned char)origen[i]);
  }
  destino[i] = '\0';
}

/* Lee el token desde el archivo indicado por argumento y limpia espacios o saltos */
static int leer_token_desde_archivo(const char *ruta, char *token, size_t tam_token) {
  FILE *fp = fopen(ruta, "r");
  if (fp == NULL) {
    fprintf(stderr, "Error: no se pudo abrir el archivo de token '%s'.\n", ruta);
    return 0;
  }

  if (fgets(token, (int)tam_token, fp) == NULL) {
    fprintf(stderr, "Error: el archivo de token '%s' esta vacio o no se pudo leer.\n", ruta);
    fclose(fp);
    return 0;
  }
  fclose(fp);

  size_t len = strlen(token);
  while (len > 0 && (token[len - 1] == '\n' || token[len - 1] == '\r' ||
                     token[len - 1] == ' ' || token[len - 1] == '\t')) {
    token[len - 1] = '\0';
    len--;
  }

  if (len == 0) {
    fprintf(stderr, "Error: el token dentro de '%s' esta vacio.\n", ruta);
    return 0;
  }

  return 1;
}

/* Registra un mensaje enviado o recibido en el archivo de texto */
static void registrar_mensaje(const char *direccion,
                              long long fecha_unix,
                              const char *nombre,
                              const char *mensaje) {
  FILE *fp = fopen(ARCHIVO_REGISTRO, "a");
  if (fp == NULL) {
    fprintf(stderr, "Advertencia: no se pudo escribir en '%s'.\n", ARCHIVO_REGISTRO);
    return;
  }

  fprintf(fp, "[%s] HoraUnix: %lld | Nombre: %s | Mensaje: %s\n",
          direccion, fecha_unix, nombre, mensaje);
  fclose(fp);
}

/* Extrae el valor de un campo de texto del JSON ("campo": "valor" o "campo":"valor") */
static int extraer_campo_texto(const char *inicio_json,
                               const char *nombre_campo,
                               char *salida,
                               size_t tam_salida) {
  char patron[128];
  snprintf(patron, sizeof(patron), "\"%s\"", nombre_campo);

  const char *p = strstr(inicio_json, patron);
  if (p == NULL) {
    return 0;
  }

  p += strlen(patron);
  while (*p != '\0' && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
    p++;
  }
  if (*p != ':') {
    return 0;
  }
  p++;
  while (*p != '\0' && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
    p++;
  }
  if (*p != '"') {
    return 0;
  }
  p++;

  size_t i = 0;
  while (*p != '\0' && *p != '"' && i + 1 < tam_salida) {
    if (*p == '\\' && *(p + 1) != '\0') {
      p++;
      if (*p == 'n') {
        salida[i++] = '\n';
      } else if (*p == 't') {
        salida[i++] = '\t';
      } else {
        salida[i++] = *p;
      }
      p++;
    } else {
      salida[i++] = *p++;
    }
  }
  salida[i] = '\0';
  return 1;
}

/* Extrae el valor entero de un campo numerico ("campo": 12345 o "campo":12345) */
static int extraer_campo_entero(const char *inicio_json,
                                const char *nombre_campo,
                                long long *valor) {
  char patron[128];
  snprintf(patron, sizeof(patron), "\"%s\"", nombre_campo);

  const char *p = strstr(inicio_json, patron);
  if (p == NULL) {
    return 0;
  }

  p += strlen(patron);
  while (*p != '\0' && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
    p++;
  }
  if (*p != ':') {
    return 0;
  }
  p++;
  while (*p != '\0' && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) {
    p++;
  }

  return sscanf(p, "%lld", valor) == 1;
}

/* Envia una respuesta por /sendMessage y la registra en el archivo de texto */
static void enviar_respuesta_telegram(const char *token,
                                      long long chat_id,
                                      long long fecha_unix,
                                      const char *nombre_usuario,
                                      const char *respuesta) {
  char texto_codificado[2048];
  codificar_url(respuesta, texto_codificado, sizeof(texto_codificado));

  char url[3072];
  snprintf(url, sizeof(url),
           "https://api.telegram.org/bot%s/sendMessage?chat_id=%lld&text=%s",
           token, chat_id, texto_codificado);

  BufferRespuesta resp = {NULL, 0};
  if (peticion_get(url, &resp)) {
    registrar_mensaje("ENVIADO", fecha_unix, nombre_usuario, respuesta);
    free(resp.datos);
  } else {
    fprintf(stderr, "Error al enviar mensaje a Telegram para chat_id %lld.\n", chat_id);
  }
}

/* Procesa un bloque de update a partir de su "update_id" */
static void procesar_update(const char *token, const char *bloque_update) {
  long long chat_id = 0;
  long long fecha_unix = 0;
  char nombre[128] = "usuario";
  char texto[1024] = "";

  const char *msg = strstr(bloque_update, "\"message\"");
  if (msg == NULL) {
    return;
  }

  const char *chat = strstr(msg, "\"chat\"");
  if (chat != NULL) {
    extraer_campo_entero(chat, "id", &chat_id);
    extraer_campo_texto(chat, "first_name", nombre, sizeof(nombre));
  }

  if (strcmp(nombre, "usuario") == 0) {
    const char *from = strstr(msg, "\"from\"");
    if (from != NULL) {
      extraer_campo_texto(from, "first_name", nombre, sizeof(nombre));
    }
  }

  extraer_campo_entero(msg, "date", &fecha_unix);
  extraer_campo_texto(msg, "text", texto, sizeof(texto));

  if (chat_id == 0 || texto[0] == '\0') {
    return;
  }

  registrar_mensaje("RECIBIDO", fecha_unix, nombre, texto);

  char texto_minuscula[1024];
  a_minusculas(texto, texto_minuscula, sizeof(texto_minuscula));

  if (strstr(texto_minuscula, "hola") != NULL) {
    char saludo[256];
    snprintf(saludo, sizeof(saludo), "Hola, %s", nombre);
    enviar_respuesta_telegram(token, chat_id, fecha_unix, nombre, saludo);
  } else if (strstr(texto_minuscula, "chau") != NULL) {
    char despedida[256];
    snprintf(despedida, sizeof(despedida), "Chau, %s! Que tengas un buen dia.", nombre);
    enviar_respuesta_telegram(token, chat_id, fecha_unix, nombre, despedida);
  }
}

int main(int argc, char *argv[]) {
  if (argc < 2) {
    fprintf(stderr, "Aviso: debe indicar la ruta del archivo con el token.\n");
    fprintf(stderr, "Uso: %s <ruta_archivo_token>\n", argv[0]);
    return 1;
  }

  char token[256];
  if (!leer_token_desde_archivo(argv[1], token, sizeof(token))) {
    return 1;
  }

  if (curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK) {
    fprintf(stderr, "Error: no se pudo inicializar libcurl.\n");
    return 1;
  }

  printf("Bot iniciado. Consultando /getUpdates cada 2 segundos...\n");
  long long ultimo_update_id = -1;

  while (1) {
    char url[512];
    if (ultimo_update_id >= 0) {
      snprintf(url, sizeof(url),
               "https://api.telegram.org/bot%s/getUpdates?offset=%lld",
               token, ultimo_update_id);
    } else {
      snprintf(url, sizeof(url),
               "https://api.telegram.org/bot%s/getUpdates",
               token);
    }

    BufferRespuesta resp = {NULL, 0};
    if (peticion_get(url, &resp)) {
      const char *cursor = resp.datos;
      while ((cursor = strstr(cursor, "\"update_id\"")) != NULL) {
        long long upd_id = 0;
        if (extraer_campo_entero(cursor, "update_id", &upd_id)) {
          procesar_update(token, cursor);
          ultimo_update_id = upd_id + 1;
        }
        cursor += strlen("\"update_id\"");
      }
      free(resp.datos);
    }else{
		fprintf(stderr, "Fallo getUpdates\n");
	}
    sleep(2);
  }

  curl_global_cleanup();
  return 0;
}