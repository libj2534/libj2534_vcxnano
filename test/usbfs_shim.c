/* LD_PRELOAD: a socket passed as "usbfd:<fd>" answers like a usbfs node with a CH343 on it.
 * Bulk transfers go over the socket, every other request succeeds. */
#include <errno.h>
#include <linux/ioctl.h>
#include <linux/usbdevice_fs.h>
#include <stdarg.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/syscall.h>
#include <unistd.h>

static const unsigned char descriptors[] = {
	18, 1, 0x00, 0x02, 2, 0, 0, 64, 0x86, 0x1A, 0xD3, 0x55, 0, 1, 0, 0, 0, 1,
	9, 2, 48, 0, 2, 1, 0, 0x80, 50,
	9, 4, 0, 0, 1, 0x02, 2, 1, 0,
	7, 5, 0x83, 3, 16, 0, 1,
	9, 4, 1, 0, 2, 0x0A, 0, 0, 0,
	7, 5, 0x02, 2, 64, 0, 0,
	7, 5, 0x82, 2, 64, 0, 0,
};
static int rewound = -1;
static struct usbdevfs_urb *queued;

static int is_socket(int fd)
{
	int type;
	socklen_t n = sizeof type;
	return !getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &n);
}

off_t lseek(int fd, off_t off, int whence)
{
	if (!is_socket(fd))
		return syscall(SYS_lseek, fd, off, whence);
	rewound = fd;
	return 0;
}

ssize_t read(int fd, void *buf, size_t n)
{
	if (fd != rewound)
		return syscall(SYS_read, fd, buf, n);
	rewound = -1;
	memcpy(buf, descriptors, sizeof descriptors);
	return sizeof descriptors;
}

int ioctl(int fd, unsigned long request, ...)
{
	va_list ap;
	va_start(ap, request);
	void *arg = va_arg(ap, void *);
	va_end(ap);
	if (!is_socket(fd))
		return (int)syscall(SYS_ioctl, fd, request, arg);
	switch (request) {
	case USBDEVFS_BULK: {
		struct usbdevfs_bulktransfer *t = arg;
		return (int)send(fd, t->data, t->len, 0);
	}
	case USBDEVFS_SUBMITURB:
		queued = arg;
		return 0;
	case USBDEVFS_DISCARDURB:
		queued = NULL;
		return 0;
	case USBDEVFS_REAPURBNDELAY: {
		if (!queued) {
			errno = EAGAIN;
			return -1;
		}
		ssize_t n = recv(fd, queued->buffer, (size_t)queued->buffer_length, MSG_DONTWAIT);
		if (n <= 0) {
			errno = n ? errno : ENODEV;
			return -1;
		}
		queued->status = 0;
		queued->actual_length = (int)n;
		*(struct usbdevfs_urb **)arg = queued;
		queued = NULL;
		return 0;
	}
	}
	return 0;
}
