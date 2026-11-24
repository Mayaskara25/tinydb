#ifndef PAGER_H
#define PAGER_H

#include <stdint.h>
#define PAGE_SIZE 4096

typedef struct {
int fd;
uint32_t page_count;
}Pager;

int pager_open(Pager *p , const char *filename) ;
void pager_close(Pager *p);
int pager_read(Pager *p , uint32_t page_id , uint8_t buffer[PAGE_SIZE]);
int pager_write(Pager *p , uint32_t page_id , const uint8_t buffer[PAGE_SIZE]);
int pager_alloc(Pager *p , uint32_t *new_page_id);

#endif

