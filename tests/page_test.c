
#include <stdio.h>
#include <string.h>
#include "pager.h"

int main(int argc, char *argv[])
{
    if (argc != 2) {
        printf("Usage: %s <database-file>\n", argv[0]);
        return 1;
    }

    Pager pager;

    if (pager_open(&pager, argv[1]) != 0)
        return 1;

    uint32_t page1, page2;

    if (pager_alloc(&pager, &page1) != 0 || pager_alloc(&pager, &page2) != 0) {
        pager_close(&pager);
        return 1;
    }

    uint8_t first[PAGE_SIZE] = {0};
    uint8_t second[PAGE_SIZE] = {0};

    strcpy((char *)first, "Hello from page A");
    strcpy((char *)second, "Hello from page B");

    pager_write(&pager, page1, first);
    pager_write(&pager, page2, second);

    printf("Allocated pages: %u, %u\n", page1, page2);

    pager_close(&pager);

    
    if (pager_open(&pager, argv[1]) != 0)
        return 1;

    uint8_t buffer[PAGE_SIZE];

    if (pager_read(&pager, page1, buffer) != 0)
        return 1;

    printf("Page %u: %s\n", page1, (char *)buffer);

    if (pager_read(&pager, page2, buffer) != 0)
        return 1;

    printf("Page %u: %s\n", page2, (char *)buffer);
    printf("Total pages: %u\n", pager.page_count);

    pager_close(&pager);
    return 0;
}

