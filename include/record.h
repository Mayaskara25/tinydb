#ifndef RECORD_H
#define RECORD_H
#include <stdint.h>
#define NAME_SIZE 32
#define RECORD_SIZE 37

typedef struct {
  uint32_t id;
  uint32_t age;
  char name[NAME_SIZE];
}Student;

void serialize_student(const Student *s , uint8_t *buffer);
void deserialize_student(const uint8_t *buffer , Student *s);

#endif




