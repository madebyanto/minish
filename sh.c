#define SYS_read		0
#define SYS_write		1
#define SYS_getpid		39
#define SYS_fork		57
#define SYS_execve		59
#define SYS_exit		60
#define SYS_waitpid		61

#define ENOENT			2
#define EINTR			4
#define EAGAIN			11
#define EACCES			13
#define ENOTDIR			20
#define EISDIR			21

#define WNOHANG			1
#define INIT_PID		1

#define IO_SIZE			4096
#define LINE_SIZE		4096
#define ARGS_SIZE		(LINE_SIZE / 2 + 1)
#define MAX_ARGS		16
#define MAX_STRING		255
#define PATH_SIZE		256

static char **envp;
static int status;

static long syscall3(long nr, long a, long b, long c)
{
	long ret;

	__asm__ volatile("syscall"
			 : "=a" (ret)
			 : "a" (nr), "D" (a), "S" (b), "d" (c)
			 : "rcx", "r11", "memory");
	return ret;
}

static __attribute__((noreturn)) void sys_exit(int code)
{
	for (;;)
		syscall3(SYS_exit, code, 0, 0);
}

static unsigned long str_len(const char *s)
{
	unsigned long n = 0;

	while (s[n])
		n++;
	return n;
}

static int str_eq(const char *a, const char *b)
{
	while (*a && *a == *b) {
		a++;
		b++;
	}
	return *a == *b;
}

static void put_mem(int fd, const char *s, unsigned long len)
{
	long n;

	while (len) {
		n = syscall3(SYS_write, fd, (long)s,
			     len < IO_SIZE ? len : IO_SIZE);
		if (n == -EINTR || n == -EAGAIN)
			continue;
		if (n <= 0)
			return;
		s += n;
		len -= n;
	}
}

static void put(int fd, const char *s)
{
	put_mem(fd, s, str_len(s));
}

static void error(const char *what, const char *msg)
{
	put(2, "minish: ");
	put(2, what);
	put(2, ": ");
	put(2, msg);
	put(2, "\n");
}

static const char *get_env(const char *name)
{
	char **e;

	for (e = envp; *e; e++) {
		const char *p = *e;
		const char *n = name;

		while (*n && *p == *n) {
			p++;
			n++;
		}
		if (!*n && *p == '=')
			return p + 1;
	}
	return 0;
}

static void prompt(void)
{
	put(1, "$ ");
}

static int read_line(char *buf)
{
	unsigned long len = 0;
	long n;
	char c;

	for (;;) {
		n = syscall3(SYS_read, 0, (long)&c, 1);
		if (n == -EINTR || n == -EAGAIN)
			continue;
		if (n <= 0) {
			if (!len)
				return 0;
			break;
		}
		if (c == '\n')
			break;
		if (c == '\b') {
			if (len) {
				len--;
				put(1, "\n");
				prompt();
				put_mem(1, buf, len);
			}
			continue;
		}
		if (c == '\t')
			c = ' ';
		if ((unsigned char)c < ' ' || len == LINE_SIZE - 1)
			continue;
		buf[len++] = c;
		put_mem(1, &c, 1);
	}
	put(1, "\n");
	buf[len] = '\0';
	return 1;
}

static int split(char *line, char **argv)
{
	int argc = 0;

	while (*line) {
		while (*line == ' ')
			*line++ = '\0';
		if (!*line)
			break;
		argv[argc++] = line;
		while (*line && *line != ' ')
			line++;
	}
	argv[argc] = 0;
	return argc;
}

static int check_args(int argc, char **argv)
{
	int i;

	if (argc > MAX_ARGS) {
		error(argv[0], "too many arguments");
		return 0;
	}
	for (i = 0; i < argc; i++) {
		if (str_len(argv[i]) > MAX_STRING) {
			error("input", "argument too long");
			return 0;
		}
	}
	return 1;
}

static long sys_execve(const char *path, char **argv)
{
	return syscall3(SYS_execve, (long)path, (long)argv, (long)envp);
}

static long exec_path(char **argv)
{
	const char *name = argv[0];
	const char *path = get_env("PATH");
	unsigned long name_len = str_len(name);
	char full[PATH_SIZE];
	long err = -ENOENT;
	long ret;
	const char *p;

	for (p = name; *p; p++)
		if (*p == '/')
			return sys_execve(name, argv);

	if (!path)
		path = "/bin:/sbin";

	for (;;) {
		const char *end = path;
		unsigned long dir_len, i, n = 0;

		while (*end && *end != ':')
			end++;
		dir_len = end - path;

		if (dir_len + name_len + 2 <= PATH_SIZE) {
			for (i = 0; i < dir_len; i++)
				full[n++] = path[i];
			if (dir_len)
				full[n++] = '/';
			for (i = 0; i <= name_len; i++)
				full[n++] = name[i];

			ret = sys_execve(full, argv);
			if (ret == -EACCES || ret == -EISDIR)
				err = ret;
			else if (ret != -ENOENT && ret != -ENOTDIR)
				return ret;
		}

		if (!*end)
			return err;
		path = end + 1;
	}
}

static long sys_waitpid(long pid, int *wstatus, int options)
{
	return syscall3(SYS_waitpid, pid, (long)wstatus, options);
}

static void reap(void)
{
	int wstatus;

	while (sys_waitpid(-1, &wstatus, WNOHANG) > 0)
		;
}

static void run(char **argv)
{
	long pid, ret;
	int wstatus;

	pid = syscall3(SYS_fork, 0, 0, 0);
	if (pid < 0) {
		error("fork", "failed");
		status = 1;
		return;
	}

	if (!pid) {
		ret = exec_path(argv);
		if (ret == -ENOENT) {
			error(argv[0], "not found");
			sys_exit(127);
		}
		error(argv[0], "cannot execute");
		sys_exit(126);
	}

	do {
		ret = sys_waitpid(-1, &wstatus, 0);
	} while (ret == -EINTR || (ret >= 0 && ret != pid));

	if (ret < 0) {
		error("wait", "failed");
		status = 1;
	} else if (wstatus & 0x7f) {
		status = 128 + (wstatus & 0x7f);
		error(argv[0], "killed by signal");
	} else {
		status = (wstatus >> 8) & 0xff;
	}
}

static void builtin_exit(int argc, char **argv, int init)
{
	const char *p;
	int code = 0;

	if (init) {
		error("exit", "cannot exit as init");
		status = 1;
		return;
	}
	if (argc == 1)
		sys_exit(status);
	if (argc > 2) {
		error("exit", "too many arguments");
		status = 1;
		return;
	}
	for (p = argv[1]; *p >= '0' && *p <= '9' && code <= 255; p++)
		code = code * 10 + (*p - '0');
	if (*p || p == argv[1] || code > 255) {
		error("exit", "invalid status");
		status = 2;
		return;
	}
	sys_exit(code);
}

static __attribute__((noreturn, used)) void start_c(long *sp)
{
	static char line[LINE_SIZE];
	static char *argv[ARGS_SIZE];
	int init = syscall3(SYS_getpid, 0, 0, 0) == INIT_PID;
	int argc;

	envp = (char **)(sp + sp[0] + 2);

	for (;;) {
		reap();
		prompt();
		if (!read_line(line)) {
			if (init)
				continue;
			break;
		}
		argc = split(line, argv);
		if (!argc)
			continue;
		if (!check_args(argc, argv))
			status = 2;
		else if (str_eq(argv[0], "exit"))
			builtin_exit(argc, argv, init);
		else
			run(argv);
	}

	put(1, "\n");
	sys_exit(status);
}

__asm__(".pushsection .text.start, \"ax\"\n"
	".globl _start\n"
	"_start:\n"
	"	xor %ebp, %ebp\n"
	"	mov %rsp, %rdi\n"
	"	call start_c\n"
	"	ud2\n"
	".popsection\n");