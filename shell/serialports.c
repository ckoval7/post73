/* SPDX-License-Identifier: MIT */
#include "shell/serialports.h"

#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#  ifndef WIN32_LEAN_AND_MEAN
#    define WIN32_LEAN_AND_MEAN
#  endif
#  include <windows.h>
#  include <setupapi.h>
#else
#  include <dirent.h>
#  include <unistd.h>
#endif

/**
 * @file serialports.c
 * @brief Listing serial ports (see serialports.h).
 */

#ifndef _WIN32

/* Read a one-line sysfs attribute, trimmed. */
static bool attr(const char *path, char *out, size_t cap)
{
	FILE *f = fopen(path, "r");
	if (!f)
		return false;
	bool ok = fgets(out, (int)cap, f) != NULL;
	fclose(f);
	if (!ok)
		return false;
	size_t n = strlen(out);
	while (n && (out[n - 1] == '\n' || out[n - 1] == '\r' || out[n - 1] == ' '))
		out[--n] = '\0';
	return out[0] != '\0';
}

/*
 * A friendly name for a tty, from the USB device it belongs to.
 *
 * sysfs puts `product` and `manufacturer` on the USB *device*, several levels
 * above the tty, so this walks up until it finds one or runs out. A port with no
 * USB parent -- a real 16550 on a motherboard -- simply has no name, and the
 * caller falls back to the node.
 */
static bool usb_name(const char *tty, char *out, size_t cap)
{
	char dir[512];
	snprintf(dir, sizeof dir, "/sys/class/tty/%s/device", tty);

	for (int up = 0; up < 6; up++) {
		char product[192], vendor[192], path[640];

		snprintf(path, sizeof path, "%s/product", dir);
		if (attr(path, product, sizeof product)) {
			snprintf(path, sizeof path, "%s/manufacturer", dir);
			if (attr(path, vendor, sizeof vendor) &&
			    strstr(product, vendor) == NULL)
				snprintf(out, cap, "%s %s", vendor, product);
			else
				snprintf(out, cap, "%s", product);
			return true;
		}

		size_t n = strlen(dir);
		if (n + 4 >= sizeof dir)
			return false;
		memcpy(dir + n, "/..", 4);
	}
	return false;
}

size_t ardop_serial_ports(ardop_serial_port *out, size_t max)
{
	DIR *d = opendir("/sys/class/tty");
	if (!d)
		return 0;

	size_t n = 0;
	struct dirent *e;
	while (n < max && (e = readdir(d)) != NULL) {
		if (e->d_name[0] == '.')
			continue;

		/*
		 * A driver bound to it is what makes a port real. Every machine
		 * has ttyS0 through ttyS31 in /dev whether or not anything is
		 * behind them, and a list that long is one nobody reads.
		 */
		char probe[512];
		snprintf(probe, sizeof probe, "/sys/class/tty/%.128s/device/driver",
			 e->d_name);
		if (access(probe, F_OK) != 0)
			continue;

		ardop_serial_port *p = &out[n];
		memset(p, 0, sizeof *p);
		snprintf(p->path, sizeof p->path, "/dev/%.120s", e->d_name);

		/* Bounded explicitly: the compiler cannot see that a sysfs
		 * product string and a device node together fit, and a name that
		 * silently lost its path would be a name an operator could not
		 * act on. */
		char friendly[192];
		if (usb_name(e->d_name, friendly, sizeof friendly))
			snprintf(p->name, sizeof p->name, "%.150s (%.28s)",
				 friendly, p->path);
		else
			snprintf(p->name, sizeof p->name, "%s", p->path);
		n++;
	}
	closedir(d);
	return n;
}

#else /* _WIN32 */

static void utf8(const wchar_t *in, char *out, size_t cap)
{
	if (WideCharToMultiByte(CP_UTF8, 0, in, -1, out, (int)cap, NULL, NULL) == 0)
		out[cap - 1] = '\0';   /* Too long: what fitted. */
}

static size_t find_port(const ardop_serial_port *all, size_t n, const char *com)
{
	size_t i = 0;
	while (i < n && _stricmp(all[i].path, com) != 0)
		i++;
	return i;
}

/*
 * The ports Windows has right now, from the list its serial drivers keep. It is
 * the only complete one: virtual ports (com0com, VSPE and others, which is how
 * CAT often reaches an SDR) are in no device class that could be asked for.
 */
static size_t list_mapped(ardop_serial_port *out, size_t max)
{
	HKEY key;
	if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DEVICEMAP\\SERIALCOMM", 0,
			  KEY_READ, &key) != ERROR_SUCCESS)
		return 0;

	size_t n = 0;
	for (DWORD i = 0; n < max; i++) {
		wchar_t device[256], port[64] = {0};
		DWORD device_len = 256, port_len = sizeof port - sizeof port[0], type;
		LONG r = RegEnumValueW(key, i, device, &device_len, NULL, &type,
				       (LPBYTE)port, &port_len);
		if (r == ERROR_MORE_DATA)
			continue;   /* Not a port name. */
		if (r != ERROR_SUCCESS)
			break;
		if (type != REG_SZ || port[0] == L'\0')
			continue;

		ardop_serial_port *p = &out[n];
		memset(p, 0, sizeof *p);
		/* The bare name, not the \\.\ form: ardop_ptt_parse applies that
		 * itself, and a bare one can be read back by an operator. */
		utf8(port, p->path, sizeof p->path);
		if (find_port(out, n, p->path) < n)
			continue;

		/* "\Device\com0com20" at least says which program made it. */
		const wchar_t *slash = wcsrchr(device, L'\\');
		char maker[96] = {0};
		utf8(slash ? slash + 1 : device, maker, sizeof maker);
		snprintf(p->name, sizeof p->name, "%.64s (%.95s)", p->path, maker);
		n++;
	}
	RegCloseKey(key);
	return n;
}

/*
 * Better names from the Ports class, where there are any: "Silicon Labs CP210x
 * USB to UART Bridge (COM3)" is exactly what an operator is looking for.
 */
static size_t name_ports(ardop_serial_port *out, size_t n, size_t max)
{
	static const GUID kPortsClass = {
		0x4d36e978, 0xe325, 0x11ce,
		{0xbf, 0xc1, 0x08, 0x00, 0x2b, 0xe1, 0x03, 0x18}
	};

	HDEVINFO set = SetupDiGetClassDevsW(&kPortsClass, NULL, NULL, DIGCF_PRESENT);
	if (set == INVALID_HANDLE_VALUE)
		return n;

	SP_DEVINFO_DATA info;
	info.cbSize = sizeof info;
	for (DWORD i = 0; SetupDiEnumDeviceInfo(set, i, &info); i++) {
		/* The port is asked for, not read out of the friendly name: not
		 * every driver puts it there. */
		HKEY key = SetupDiOpenDevRegKey(set, &info, DICS_FLAG_GLOBAL, 0,
						DIREG_DEV, KEY_READ);
		if (key == INVALID_HANDLE_VALUE)
			continue;
		wchar_t port[64] = {0};
		DWORD len = sizeof port - sizeof port[0], type = 0;
		LONG r = RegQueryValueExW(key, L"PortName", NULL, &type, (LPBYTE)port, &len);
		RegCloseKey(key);
		if (r != ERROR_SUCCESS || type != REG_SZ || _wcsnicmp(port, L"COM", 3) != 0)
			continue;   /* An LPT port, or something without one. */

		char com[64];
		utf8(port, com, sizeof com);
		size_t at = find_port(out, n, com);
		if (at == n) {
			if (n >= max)
				continue;
			memset(&out[n], 0, sizeof out[n]);
			snprintf(out[n].path, sizeof out[n].path, "%s", com);
			snprintf(out[n].name, sizeof out[n].name, "%s", com);
			n++;
		}

		wchar_t wide[128] = {0};
		const DWORD cap = sizeof wide - sizeof wide[0];
		if (!SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_FRIENDLYNAME,
						       NULL, (PBYTE)wide, cap, NULL)
		    && !SetupDiGetDeviceRegistryPropertyW(set, &info, SPDRP_DEVICEDESC,
							  NULL, (PBYTE)wide, cap, NULL))
			continue;
		char friendly[ARDOP_PORT_NAME_MAX], tail[70];
		utf8(wide, friendly, sizeof friendly);
		snprintf(tail, sizeof tail, "(%s)", com);
		if (strstr(friendly, tail))
			snprintf(out[at].name, sizeof out[at].name, "%s", friendly);
		else
			snprintf(out[at].name, sizeof out[at].name, "%.120s %s", friendly, tail);
	}
	SetupDiDestroyDeviceInfoList(set);
	return n;
}

size_t ardop_serial_ports(ardop_serial_port *out, size_t max)
{
	return name_ports(out, list_mapped(out, max), max);
}

#endif /* _WIN32 */
