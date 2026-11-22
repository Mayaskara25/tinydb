#include<stdio.h>

int main( int argc , const char* argv[]) {


  if(argc < 2) {
    printf("Usage: %s <database_file>\n", argv[0]);
        return 1;
  }

  printf("tinydb started\n");
  printf("database file : %s\n" , argv[1]);

  return 0;
}
