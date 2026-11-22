#include<stdio.h>


#include<stdlib.h>
#include<string.h>
#include "record.h"
#include<stdint.h>


int find_student(FILE *db, uint32_t id, Student *result)
{
    uint8_t buffer[RECORD_SIZE];

    rewind(db);

    while (fread(buffer, 1, RECORD_SIZE, db) == RECORD_SIZE) {
        Student student;
        deserialize_student(buffer, &student);

        if (student.id == id) {
            *result = student;
            return 1;
        } 
    }

    return 0;
}

int main(int argc, char *argv[])
{
    if (argc < 4) {
        printf("Usage:\n");
        printf("  %s <file> insert <id> <age> <name>\n", argv[0]);
        printf("  %s <file> get <id>\n", argv[0]);
        return 1;
    }

    const char *filename = argv[1];
    const char *command = argv[2];

    FILE *db = fopen(filename, "r+b");

    if (db == NULL) {
        db = fopen(filename, "w+b");
    }

    if (db == NULL) {
        perror("Cannot open database");
        return 1;
    }

    // INSERT operation
    if (strcmp(command, "insert") == 0 && argc == 6) {

        unsigned long id = strtoul(argv[3], NULL, 10);
        unsigned long age = strtoul(argv[4], NULL, 10);
        const char *name = argv[5];

        if (id > UINT32_MAX || age > UINT8_MAX ||
            strlen(name) >= NAME_SIZE) {
            printf("Invalid student data\n");
            fclose(db);
            return 1;
        }

        Student student = {0};
        student.id = (uint32_t)id;
        student.age = (uint8_t)age;
        strcpy(student.name, name);

        Student existing;

        if (find_student(db, student.id, &existing)) {
            printf("ID already exists\n");
            fclose(db);
            return 1;
        }

        uint8_t buffer[RECORD_SIZE];
        serialize_student(&student, buffer);

        fseek(db, 0, SEEK_END);

        if (fwrite(buffer, 1, RECORD_SIZE, db) != RECORD_SIZE) {
            perror("Write failed");
            fclose(db);
            return 1;
        }

        printf("Inserted student %u\n", student.id);
    }

    // GET operation
    else if (strcmp(command, "get") == 0 && argc == 4) {

        uint32_t id = (uint32_t)strtoul(argv[3], NULL, 10);
        Student student;

        if (find_student(db, id, &student)) {
            printf("ID: %u\n", student.id);
            printf("Name: %s\n", student.name);
            printf("Age: %u\n", student.age);
        } else {
            printf("Student not found\n");
        }
    }

    else {
        printf("Unknown command or invalid arguments\n");
    }

    fclose(db);
    return 0;
}
