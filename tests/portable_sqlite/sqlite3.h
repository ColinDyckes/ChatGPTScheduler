// Minimal SQLite C ABI declarations solely for Linux test hosts with the
// system libsqlite3 runtime but no development header. Windows uses the bundled SQLite header.
#pragma once
extern "C" {
typedef struct sqlite3 sqlite3;
typedef struct sqlite3_stmt sqlite3_stmt;
typedef struct sqlite3_backup sqlite3_backup;
typedef void (*sqlite3_destructor_type)(void*);
int sqlite3_open_v2(const char*,sqlite3**,int,const char*);
int sqlite3_close(sqlite3*);
int sqlite3_close_v2(sqlite3*);
int sqlite3_busy_timeout(sqlite3*,int);
int sqlite3_exec(sqlite3*,const char*,int(*)(void*,int,char**,char**),void*,char**);
int sqlite3_prepare_v2(sqlite3*,const char*,int,sqlite3_stmt**,const char**);
int sqlite3_finalize(sqlite3_stmt*);
int sqlite3_bind_text(sqlite3_stmt*,int,const char*,int,sqlite3_destructor_type);
int sqlite3_bind_null(sqlite3_stmt*,int);
int sqlite3_step(sqlite3_stmt*);
const unsigned char* sqlite3_column_text(sqlite3_stmt*,int);
int sqlite3_column_type(sqlite3_stmt*,int);
int sqlite3_column_bytes(sqlite3_stmt*,int);
sqlite3_backup* sqlite3_backup_init(sqlite3*,const char*,sqlite3*,const char*);
int sqlite3_backup_step(sqlite3_backup*,int);
int sqlite3_backup_finish(sqlite3_backup*);
}
#define SQLITE_OK 0
#define SQLITE_NULL 5
#define SQLITE_ROW 100
#define SQLITE_DONE 101
#define SQLITE_OPEN_READONLY 1
#define SQLITE_OPEN_READWRITE 2
#define SQLITE_OPEN_CREATE 4
#define SQLITE_TRANSIENT ((sqlite3_destructor_type)-1)
