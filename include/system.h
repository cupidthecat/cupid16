/** @file Shared 16-bit types, disk structures and kernel entry points. */
#ifndef CUPID_SYSTEM_H
#define CUPID_SYSTEM_H

typedef unsigned char byte;
typedef unsigned int word;
typedef unsigned long dword;

#define SECTOR 512
#define LINE 128
#define BLOCKS 4096
#define FIRST_DATA 12
#define ROOT 1
#define FILE_NODE 1
#define DIR_NODE 2
#define DIRECT 8
#define MAX_BLOCKS (DIRECT + 256)
#define NAME_SIZE 30
#define COMMIT_BLOCK 2
#define HOME_INODES 3
#define LOG_BITMAP 7
#define LOG_INODES 8
#define COMMIT_MAGIC 0xc016U
#define KERNEL_PATH "/boot/kernel"
#define PREVIOUS_KERNEL "/boot/kernel.old"
#define KERNEL_LIMIT 0xe000U

typedef struct {
    word type, links;
    dword size;
    word direct[DIRECT], indirect, sum, reserved[2];
} Node;

typedef struct {
    word ino;
    char name[NAME_SIZE];
} Entry;

typedef char check_layout[sizeof(Node) == 32 && sizeof(Entry) == 32 && sizeof(void *) == 2 &&
                                  sizeof(dword) == 4
                              ? 1
                              : -1];

word geometry(word drive);
int transfer(word dx, word cx, void *buf, word op);
word key(void);
word idle_key(void);
void clear(void *dest, word count);
word shifts(void);
void putch(word ch);
void reboot(void);
void print(const char *s);
int mount(word drive, word start, word count);
int disk(word block, void *buf, int write);
int inode(word ino, Node *node);
int read_block(const Node *node, word index, void *buf);
word lookup(const char *path, Node *node);
word lookup_table(word table, const char *path, Node *node);
int journal_record(const word *record);
word checksum(word sum, const byte *buf, word count);
int same_bytes(const void *a, const void *b, word count);
int equal(const char *a, const char *b);
int writable_mount(int recovery);
int fsck(void);
void number(dword n);
void memory(word conventional);
int readline(char *line);
int list(const Node *node);
int cat(const Node *node);
/* A fill callback may return UNCHANGED for a range of its own saved file. */
#define UNCHANGED 2
typedef int (*FillBlock)(word index, byte *buf, word size);
void offline_check(int repair);
const char *restore_kernel(FillBlock fill, word size, word sum);
const char *install_kernel(FillBlock fill, word size, word sum);
const char *rollback_kernel(void);
typedef struct {
    const Node *source;
    FillBlock fill;
    dword size;
    Node *saved;
    int create_only, use_draft;
} Save;

/* The journal publishes the text and this record together. An empty
   record means no draft, even if the last edit removed every byte. */
#define DRAFT_TEXT "/var/draft"
#define DRAFT_INFO "/var/draft.info"
typedef struct {
    word version, fresh;
    dword cursor, original_size;
    word original_sum;
    char path[LINE];
} Draft;

int load_draft(Draft *record, Node *text);
const char *write_draft(const Draft *record, const Save *input);
const char *discard_draft(void);
int recover_text(char *cwd);
const char *store(char *path, const Save *input);
int verify_file(const Node *node);
void *memcpy(void *dest, const void *src, word n);
const char *start_output(char *path, int append, int (*running)(const Node *));
int write_output(const byte *data, word size);
const char *finish_output(int success);
void protect_script(const char *path);
void copy(char *dst, const char *src);
int path_for(const char *arg, char *out);
int editing(const char *path);
int program_name(const char *name);
typedef struct {
    char input[LINE], output[LINE];
    int append;
} Redirect;
#define STAGES 4
typedef struct {
    Node node;
    const char *args;
} Stage;
void pipeline(Stage *stages, word count, Redirect *io, const char *line);
void launch(const Node *node, const char *args, Redirect *io);
extern word program_status;
int break_pending(void);
int job_interrupted(void);
enum ShellResult { SHELL_CONTINUE, SHELL_SYNTAX, SHELL_EXIT };
enum ShellResult shell_command(char *line, int scripted);
word run_script(const char *path, char *cwd);
int desktop(char *cwd);
void edit_path(char *cwd, char *path, int viewing);
void document_shell(const char *path);
void main16(word drive, word start, word count, word kb);

#endif
