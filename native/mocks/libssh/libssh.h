#pragma once
#include <stddef.h>
#include <stdint.h>
typedef struct ssh_session_struct *ssh_session;
typedef struct ssh_channel_struct *ssh_channel;
#define SSH_OK 0
#define SSH_ERROR (-1)
#define SSH_AGAIN (-2)
#define SSH_EOF (-127)
#define SSH_AUTH_SUCCESS 0
#define SSH_AUTH_DENIED 1
#define SSH_OPTIONS_HOST 0
#define SSH_OPTIONS_PORT 1
#define SSH_OPTIONS_USER 2
static inline ssh_session ssh_new(void) { return nullptr; }
static inline void ssh_free(ssh_session s) { (void)s; }
static inline int ssh_options_set(ssh_session s, int t, const void *v) { (void)s;(void)t;(void)v; return SSH_ERROR; }
static inline int ssh_connect(ssh_session s) { (void)s; return SSH_ERROR; }
static inline void ssh_disconnect(ssh_session s) { (void)s; }
static inline const char *ssh_get_error(void *s) { (void)s; return "SSH unavailable in native mock"; }
static inline int ssh_userauth_password(ssh_session s, const char *u, const char *p) { (void)s;(void)u;(void)p; return SSH_AUTH_DENIED; }
static inline ssh_channel ssh_channel_new(ssh_session s) { (void)s; return nullptr; }
static inline void ssh_channel_free(ssh_channel c) { (void)c; }
static inline int ssh_channel_open_session(ssh_channel c) { (void)c; return SSH_ERROR; }
static inline int ssh_channel_request_pty(ssh_channel c) { (void)c; return SSH_ERROR; }
static inline int ssh_channel_change_pty_size(ssh_channel c, int cols, int rows) { (void)c;(void)cols;(void)rows; return SSH_ERROR; }
static inline int ssh_channel_request_shell(ssh_channel c) { (void)c; return SSH_ERROR; }
static inline int ssh_channel_request_exec(ssh_channel c, const char *cmd) { (void)c;(void)cmd; return SSH_ERROR; }
static inline int ssh_channel_read_nonblocking(ssh_channel c, void *d, uint32_t l, int err) { (void)c;(void)d;(void)l;(void)err; return 0; }
static inline int ssh_channel_write(ssh_channel c, const void *d, uint32_t l) { (void)c;(void)d;(void)l; return SSH_ERROR; }
static inline int ssh_channel_is_open(ssh_channel c) { (void)c; return 0; }
static inline int ssh_channel_is_closed(ssh_channel c) { (void)c; return 1; }
static inline int ssh_channel_is_eof(ssh_channel c) { (void)c; return 1; }
static inline int ssh_channel_send_eof(ssh_channel c) { (void)c; return SSH_OK; }
static inline int ssh_channel_close(ssh_channel c) { (void)c; return SSH_OK; }
