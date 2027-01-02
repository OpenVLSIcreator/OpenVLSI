/* What Magic's source takes from Unix and Windows lacks, in every file of it (build.sh): as Windows has it where it has the like, and else the answer that a
   system without the thing would give. A run of magic.exe is a script's, with no terminal, no display and no other process of its own. */
#ifndef OPENVLSI_POSIX_H
#define OPENVLSI_POSIX_H
#include <direct.h>
#include <errno.h>
#include <fcntl.h>
#include <io.h>
#include <process.h>
#include <signal.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <time.h>
#include <unistd.h>

typedef int uid_t;
typedef int gid_t;
typedef unsigned int u_int;
typedef unsigned char u_char;
typedef unsigned long u_long;
#define bcopy(from, to, n) memmove((to), (from), (n))
#define bzero(at, n) memset((at), 0, (n))
#define bcmp(a, b, n) memcmp((a), (b), (n))
#define random() rand()
#define srandom(seed) srand(seed)
static inline int getuid(void) { return 0; }
static inline int geteuid(void) { return 0; }

/* files: no links, and a lock that nobody has */
#define lstat(path, st) stat((path), (st))
#ifndef S_ISLNK
#define S_ISLNK(mode) 0
#endif
#ifndef S_IFLNK
#define S_IFLNK 0120000
#endif
#ifndef S_IFSOCK
#define S_IFSOCK 0140000
#endif
#define fchmod(fd, mode) 0
#define mkdir(path, mode) _mkdir(path)
#define pipe(fds) _pipe((fds), 4096, _O_BINARY)
#define F_GETFL 3
#define F_SETFL 4
#define F_GETLK 5
#define F_SETLK 6
#define F_RDLCK 0
#define F_WRLCK 1
#define F_UNLCK 2
struct flock { short l_type, l_whence; long long l_start, l_len; int l_pid; };
static inline int fcntl(int fd, int what, ...) {
    if (what == F_GETLK) {
        __builtin_va_list a;
        __builtin_va_start(a, what);
        __builtin_va_arg(a, struct flock*)->l_type = F_UNLCK;
        __builtin_va_end(a);
    }
    (void)fd;
    return 0;
}
#define MAP_ANON 1
#define MAP_ANONYMOUS 1
#define MAP_PRIVATE 2
#define PROT_READ 1
#define PROT_WRITE 2
#define MAP_FAILED ((void*)-1)
static inline void* mmap(void* at, size_t n, int prot, int flags, int fd, long long from) {
    void* p = calloc(1, n);
    (void)at, (void)prot, (void)flags, (void)fd, (void)from;
    return p ? p : MAP_FAILED;
}

/* other processes: none can be started this way, and what starts one says that it could not */
#define WNOHANG 1
#define WIFEXITED(status) 1
#define WEXITSTATUS(status) (status)
#define WIFSIGNALED(status) 0
#define WTERMSIG(status) 0
static inline int fork(void) { errno = ENOSYS; return -1; }
static inline int vfork(void) { errno = ENOSYS; return -1; }
static inline int wait(int* status) { (void)status; errno = ECHILD; return -1; }
static inline int waitpid(int pid, int* status, int how) { (void)pid, (void)status, (void)how; errno = ECHILD; return -1; }
static inline int kill(int pid, int signal) { (void)pid, (void)signal; errno = ENOSYS; return -1; }

/* signals: those Windows has; the others are never sent */
#define SIGHUP 101
#define SIGQUIT 102
#define SIGTRAP 103
#define SIGBUS 104
#define SIGSYS 105
#define SIGPIPE 106
#define SIGALRM 107
#define SIGTSTP 108
#define SIGCONT 109
#define SIGIO 110
#define SIGPOLL SIGIO
#define SIGWINCH 111
#define SIGCHLD 112
#define SIGKILL 113
#define SIGXCPU 114
#define SIGUSR1 115
#define SIGUSR2 116
#define SIGEMT 117
#define SIGSTOP 118
struct sigaction { void (*sa_handler)(int); int sa_mask, sa_flags; };
#define SA_RESTART 0
#define sigemptyset(set) (*(set) = 0)
#define sigaddset(set, one) ((void)(set), 0)
static inline int sigaction(int which, const struct sigaction* now, struct sigaction* was) {
    (void)was;
    if (now && which < 100) signal(which, now->sa_handler);
    return 0;
}
#define sigsetmask(mask) 0
#define sigblock(mask) 0
#define ITIMER_REAL 0
struct itimerval { struct timeval it_interval, it_value; };
#define setitimer(which, now, was) 0

/* the time a process took */
struct tms { clock_t tms_utime, tms_stime, tms_cutime, tms_cstime; };
static inline clock_t times(struct tms* t) {
    if (t) t->tms_utime = clock(), t->tms_stime = t->tms_cutime = t->tms_cstime = 0;
    return clock();
}
#define RUSAGE_SELF 0
#define RLIMIT_NOFILE 7
#define RLIMIT_STACK 3
typedef unsigned long long rlim_t;
struct rusage { struct timeval ru_utime, ru_stime; long ru_maxrss; };
struct rlimit { rlim_t rlim_cur, rlim_max; };
static inline int getrusage(int who, struct rusage* r) {
    const clock_t now = clock();
    (void)who;
    memset(r, 0, sizeof *r);
    r->ru_utime.tv_sec = now / CLOCKS_PER_SEC;
    r->ru_utime.tv_usec = (now % CLOCKS_PER_SEC) * (1000000 / CLOCKS_PER_SEC);
    return 0;
}
static inline int getrlimit(int what, struct rlimit* r) { (void)what; r->rlim_cur = r->rlim_max = 2048; return 0; }
#define setrlimit(what, r) 0

/* a terminal: none */
struct termios { int c_iflag, c_oflag, c_cflag, c_lflag; unsigned char c_cc[32]; };
#define ICANON 1
#define ECHO 2
#define ISIG 4
#define VMIN 0
#define VTIME 1
#define VEOF 2
#define VKILL 3
#define VERASE 4
#define VINTR 5
#define VWERASE 6
#define VREPRINT 7
#define VLNEXT 8
#define TCSANOW 0
#define TCSADRAIN 1
#define tcgetattr(fd, t) (memset((t), 0, sizeof *(t)), -1)
#define tcsetattr(fd, how, t) 0
static inline char* ttyname() { return 0; }
#define FIONREAD 1
static inline int ioctl(int fd, unsigned long what, ...) { (void)fd, (void)what; errno = ENOTTY; return -1; }
#ifndef FD_SETSIZE
#define FD_SETSIZE 64
typedef struct { unsigned long long bits; } fd_set;
#define FD_ZERO(s) ((s)->bits = 0)
#define FD_SET(fd, s) ((s)->bits |= 1ull << (fd))
#define FD_CLR(fd, s) ((s)->bits &= ~(1ull << (fd)))
#define FD_ISSET(fd, s) (((s)->bits >> (fd)) & 1)
#endif
static inline int nothingToRead(void) { return 0; }
#define select(n, r, w, e, t) nothingToRead()

/* users, by name: none but this one, whose folder HOME or Windows says */
struct passwd { char *pw_name, *pw_dir; };
static inline struct passwd* getpwnam(const char* name) { (void)name; return 0; }
static inline struct passwd* getpwuid(int id) { (void)id; return 0; }

/* GDS is written with its high bytes first */
#define htons(x) __builtin_bswap16((uint16_t)(x))
#define ntohs(x) __builtin_bswap16((uint16_t)(x))
#define htonl(x) __builtin_bswap32((uint32_t)(x))
#define ntohl(x) __builtin_bswap32((uint32_t)(x))

/* a path from the root: /a, or Windows' C:/a */
static inline int rooted(const char* p) { return p[0] == '/' || (((p[0] | 32) >= 'a' && (p[0] | 32) <= 'z') && p[1] == ':' && (p[2] == '/' || p[2] == '\\')); }
/* whether the colon at p ends an entry of a search path, and is not a drive's */
static inline int endsEntry(const char* p, const char* from) { return *p == ':' && !(p == from + 1 && (p[1] == '/' || p[1] == '\\')); }
#endif
