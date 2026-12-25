#pragma once
// Mensagens para o computador (Monitor Serie). Desligadas: com o cabo USB ligado
// e ninguem a ler, cada mensagem podia parar o programa.
// Para as ver: #define LOG_SERIAL 1 no config.h
#ifndef LOG_SERIAL
#define LOG_SERIAL 0
#endif

#if !LOG_SERIAL
struct NoSerial {
  template <typename... A> void begin(A...) {}
  template <typename... A> void print(A...) {}
  template <typename... A> void println(A...) {}
  template <typename... A> void printf(const char *, A...) {}
};
static NoSerial noSerial __attribute__((unused));
#undef Serial
#define Serial noSerial
#endif
