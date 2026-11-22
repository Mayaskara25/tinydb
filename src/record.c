#include "record.h"
#include <string.h>

void serialize_student(const Student *s , uint8_t *buffer){ 
 buffer[0] = s->id & 0xFF ;
 buffer[1] = (s->id >> 8) & 0xFF ;
 buffer[2] = (s->id >> 16 ) & 0xFF ;
 buffer[3] = (s->id >> 24 ) & 0xFF;

 buffer[4] = s->age ;
 memcpy(buffer + 5, s->name, NAME_SIZE);





}

void deserialize_student(const uint8_t *buffer , Student *s){

 s->id = (uint32_t)buffer[0] | ( ( uint32_t)buffer[1] << 8) | ((uint32_t)buffer[2] << 16 ) | (( uint32_t)buffer[3]  << 24) ;
 s->age = buffer[4] ;
memcpy(s->name, buffer + 5, NAME_SIZE);
s->name[NAME_SIZE - 1] = '\0';




}
