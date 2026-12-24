/**
 * What a log line may say once it leaves this machine (logsanitize.h). One
 * sanitizer for the crash report (crash_report.c, which writes every line
 * of it through this) and the match log upload (netlogup_io.c).
 *
 * - the home folder (as the environment has it, any case, either slash) ->
 *   the tag (%USERPROFILE% / ~); and any <drive>:\Users\<x>, /home/<x>,
 *   /Users/<x> -> %USERPROFILE% / ~ (a name with no separator after it: the
 *   rest of the path goes too); a UNC \\<server> -> \\x
 * - IPv4 -> x.x.x.x, IPv6 -> x:x::x (127.0.0.1, 0.0.0.0, ::1 stay)
 * - key=value where the key (any case, quoted or not, spaces around the =)
 *   names a password, secret, token or ends in "key" (not the bare "key" a
 *   hit record's shot key is) -> key=<redacted>; at the start of a line (an
 *   ini line) the value is the rest of the line
 * - an address's host name -> <host>: the value of join_addr=, master=,
 *   addr=, host=, url=, server=, *_addr=, *_url=, *_host=, log_upload_sites=,
 *   and the word after "connecting to ", "master ", "joining ", "rejoin "
 *   when it holds a dot or a colon (a port and a scheme are kept)
 *
 * Prefers over-masking to leaking. The netlog's records (key=, local=,
 * hostme=..., floats with one dot each) match none of the rules; the
 * harness checks that a netlog passes unchanged.
 *
 * No libc, no heap, no state: a crash handler calls it.
 */
#include "logsanitize.h"

#define LS_RANGES 32

enum { LS_SECRET = 1, LS_HOST = 2 };

struct lsRange {
	int a, b, kind;
};

static int lsLower(int c)
{
	return (c >= 'A' && c <= 'Z') ? c + 32 : c;
}

static int lsDigit(int c)
{
	return c >= '0' && c <= '9';
}

static int lsAlpha(int c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static int lsAlnum(int c)
{
	return lsDigit(c) || lsAlpha(c) || c == '_';
}

static int lsHex(int c)
{
	return lsDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static int lsSpace(int c)
{
	return c == ' ' || c == '\t';
}

static int lsEol(int c)
{
	return c == '\0' || c == '\n' || c == '\r';
}

/* the end of the line for a scan (a bare \r inside a line ends a value, not the scan) */
static int lsEnd(int c)
{
	return c == '\0' || c == '\n';
}

static int lsLen(const char *s)
{
	int n = 0;
	while (s[n]) {
		n++;
	}
	return n;
}

/* s starts with p: any case, \ and / alike */
static int lsFold(const char *s, const char *p)
{
	while (*p) {
		int a = lsLower((unsigned char)*s++), b = lsLower((unsigned char)*p++);
		if (a == '\\') {
			a = '/';
		}
		if (b == '\\') {
			b = '/';
		}
		if (a != b) {
			return 0;
		}
	}
	return 1;
}

/* the key k[0..n) (lower case) is w / contains w / ends with w */
static int lsKeyIs(const char *k, int n, const char *w)
{
	int i;
	for (i = 0; i < n && w[i]; i++) {
		if (lsLower((unsigned char)k[i]) != w[i]) {
			return 0;
		}
	}
	return i == n && w[i] == '\0';
}

static int lsKeyHas(const char *k, int n, const char *w)
{
	const int wl = lsLen(w);
	int i, j;
	for (i = 0; i + wl <= n; i++) {
		for (j = 0; j < wl && lsLower((unsigned char)k[i + j]) == w[j]; j++) {
		}
		if (j == wl) {
			return 1;
		}
	}
	return 0;
}

static int lsKeyEnds(const char *k, int n, const char *w)
{
	const int wl = lsLen(w);
	return n >= wl && lsKeyIs(k + n - wl, wl, w);
}

static int lsSecretKey(const char *k, int n)
{
	return lsKeyHas(k, n, "password") || lsKeyHas(k, n, "passwd") || lsKeyHas(k, n, "passphrase") || lsKeyHas(k, n, "secret")
		|| lsKeyHas(k, n, "token") || lsKeyHas(k, n, "credential") || lsKeyHas(k, n, "auth") || (n > 3 && lsKeyEnds(k, n, "key"))
		|| lsKeyEnds(k, n, "pwd") || lsKeyIs(k, n, "pass") || lsKeyEnds(k, n, "_pass") || lsKeyEnds(k, n, "-pass");
}

static int lsHostKey(const char *k, int n)
{
	static const char *const exact[] = { "addr", "address", "join_addr", "master", "host", "hostname", "url", "server", "sites",
		"log_upload_sites", "remote", "dest", "proxy", 0 };
	int i;
	for (i = 0; exact[i]; i++) {
		if (lsKeyIs(k, n, exact[i])) {
			return 1;
		}
	}
	return lsKeyEnds(k, n, "_addr") || lsKeyEnds(k, n, "_url") || lsKeyEnds(k, n, "_host") || lsKeyEnds(k, n, "join")
		|| lsKeyEnds(k, n, "_master") || lsKeyEnds(k, n, "_server") || lsKeyEnds(k, n, "_proxy");
}

static int lsKeyChar(int c)
{
	return lsAlnum(c) || c == '.' || c == '-';
}

/* a value that looks like an address: a dot or a colon in it */
static int lsAddrLike(const char *v, int n)
{
	int i;
	for (i = 0; i < n; i++) {
		if (v[i] == '.' || v[i] == ':') {
			return 1;
		}
	}
	return 0;
}

/* the line's masked ranges; ovf = where a full table began to lose ranges
 * (the emitter redacts from there to the end of the line) */
struct lsScan {
	struct lsRange r[LS_RANGES];
	int nr, ovf;
};

static void lsAdd(struct lsScan *sc, int a, int b, int kind)
{
	int i;
	if (b <= a) {
		return;
	}
	for (i = 0; i < sc->nr; i++) {
		if (a < sc->r[i].b && b > sc->r[i].a) {
			if (kind == LS_SECRET) {   /* a secret inside an address (?token=): the secret wins, over both */
				sc->r[i].kind = LS_SECRET;
				if (a < sc->r[i].a) {
					sc->r[i].a = a;
				}
				if (b > sc->r[i].b) {
					sc->r[i].b = b;
				}
			}
			return;
		}
	}
	if (sc->nr >= LS_RANGES) {
		if (a < sc->ovf) {
			sc->ovf = a;
		}
		return;
	}
	sc->r[sc->nr].a = a;
	sc->r[sc->nr].b = b;
	sc->r[sc->nr].kind = kind;
	sc->nr++;
}

/* the key ending at ke (spaces and a quote before it skipped): its start */
static int lsKeyStart(const char *in, int *pke)
{
	int ke = *pke, ks;
	while (ke > 0 && lsSpace((unsigned char)in[ke - 1])) {
		ke--;
	}
	if (ke > 0 && (in[ke - 1] == '"' || in[ke - 1] == '\'')) {
		ke--;
	}
	ks = ke;
	while (ks > 0 && lsKeyChar((unsigned char)in[ks - 1])) {
		ks--;
	}
	*pke = ke;
	return ks;
}

/* the value from vs: quoted, to the end of the line (rest), or to the next blank */
static int lsValueEnd(const char *in, int *pvs, int rest)
{
	int vs = *pvs, ve;
	while (lsSpace((unsigned char)in[vs])) {
		vs++;
	}
	if (in[vs] == '"' || in[vs] == '\'') {
		const char q = in[vs];
		ve = ++vs;
		while (!lsEol((unsigned char)in[ve]) && in[ve] != q) {
			ve++;
		}
	} else {
		ve = vs;
		while (!lsEol((unsigned char)in[ve]) && (rest || !lsSpace((unsigned char)in[ve]))) {
			ve++;
		}
		while (rest && ve > vs && lsSpace((unsigned char)in[ve - 1])) {
			ve--;
		}
	}
	*pvs = vs;
	return ve;
}

/* key=value pairs (and "key: value", "--key value" for secrets): secrets'
 * values, addresses' host parts. A bare \r ends a value, not the scan */
static void lsScanPairs(const char *in, struct lsScan *sc)
{
	int e;
	for (e = 0; !lsEnd((unsigned char)in[e]); e++) {
		int ke, ks, vs, ve, rest, k;
		const int colon = (in[e] == ':' && in[e + 1] == ' ');
		if (in[e] == '-' && in[e + 1] == '-' && (e == 0 || lsSpace((unsigned char)in[e - 1]))) {
			/* --password x */
			ks = e + 2;
			ke = ks;
			while (lsKeyChar((unsigned char)in[ke])) {
				ke++;
			}
			if (ke > ks && in[ke] == ' ' && lsSecretKey(in + ks, ke - ks)) {
				vs = ke + 1;
				ve = lsValueEnd(in, &vs, 0);
				lsAdd(sc, vs, ve, LS_SECRET);
			}
			continue;
		}
		if (in[e] != '=' && !colon) {
			continue;
		}
		ke = e;
		ks = lsKeyStart(in, &ke);
		if (ks == ke) {
			continue;
		}
		rest = 1;   /* only blanks (or a quote) before the key: an ini line - the value is the rest */
		for (k = 0; k < ks; k++) {
			if (!lsSpace((unsigned char)in[k]) && in[k] != '"' && in[k] != '\'') {
				rest = 0;
				break;
			}
		}
		if (ks >= 4 && lsFold(in + ks - 4, "env ")) {
			rest = 1;   /* "ge: sys: env GE_NET_PASSWORD=two words": an environment value may hold spaces */
		}
		if (colon) {
			if (!lsSecretKey(in + ks, ke - ks)) {
				continue;   /* "ge: net:" and the like: only a secret's "key: value" */
			}
			rest = 1;
		}
		vs = e + (colon ? 2 : 1);
		ve = lsValueEnd(in, &vs, rest);
		if (ve <= vs) {
			continue;
		}
		if (lsSecretKey(in + ks, ke - ks)) {
			int digits = (lsKeyIs(in + ks, ke - ks, "pass") && ve - vs <= 3), d;
			for (d = vs; digits && d < ve; d++) {
				digits = lsDigit((unsigned char)in[d]);
			}
			if (digits) {
				continue;   /* pass=2: a render / AI pass counter, not a password (as key= is a shot key) */
			}
			if (!(ve - vs == 5 && lsFold(in + vs, "(set)"))) {
				lsAdd(sc, vs, ve, LS_SECRET);
			}
		} else if (lsHostKey(in + ks, ke - ks) && lsAddrLike(in + vs, ve - vs)) {
			lsAdd(sc, vs, ve, LS_HOST);
		}
	}
}

/* the word after a phrase that names an address ("connecting to <x>",
 * "master `<x>`") */
static void lsScanPhrases(const char *in, struct lsScan *sc)
{
	static const char *const ph[] = { "connecting to ", "master ", "joining ", "rejoin ", "rejoining ", 0 };
	int i, k;
	for (i = 0; !lsEnd((unsigned char)in[i]); i++) {
		for (k = 0; ph[k]; k++) {
			if ((i == 0 || !lsAlnum((unsigned char)in[i - 1])) && lsFold(in + i, ph[k])) {
				int vs = i + lsLen(ph[k]), ve;
				while (in[vs] == '`' || in[vs] == '\'' || in[vs] == '"' || in[vs] == '(') {
					vs++;
				}
				ve = vs;
				while (!lsEol((unsigned char)in[ve]) && !lsSpace((unsigned char)in[ve]) && in[ve] != '`' && in[ve] != '\'' && in[ve] != '"'
					&& in[ve] != ',' && in[ve] != ')') {
					ve++;
				}
				if (ve > vs && lsAddrLike(in + vs, ve - vs)) {
					lsAdd(sc, vs, ve, LS_HOST);
				}
			}
		}
	}
}

struct lsOut {
	char *p;
	int n, cap;
};

static void lsPutc(struct lsOut *o, char c)
{
	if (o->n < o->cap - 1) {
		o->p[o->n++] = c;
	}
}

static void lsPuts(struct lsOut *o, const char *s)
{
	while (*s) {
		lsPutc(o, *s++);
	}
}

static void lsPutn(struct lsOut *o, const char *s, int n)
{
	int i;
	for (i = 0; i < n; i++) {
		lsPutc(o, s[i]);
	}
}

/* an address value, entry by entry of a list (log_upload_sites): the scheme
 * and the port kept, user:password@ dropped, the host -> <host> (this
 * machine's own - localhost, 127.0.0.1, [::1] - kept), the path kept up to
 * a query (?... -> ?<redacted>). A loop, not recursion: a crash handler's
 * stack cannot take a line of commas */
static void lsPutHost(struct lsOut *o, const char *v, int n)
{
	int p = 0;
	while (p <= n) {
		int e = p, i, h, ae, j;
		while (e < n && v[e] != ',') {
			e++;
		}
		i = p;
		if (e - i >= 8 && lsFold(v + i, "https://")) {
			i += 8;
		} else if (e - i >= 7 && lsFold(v + i, "http://")) {
			i += 7;
		}
		lsPutn(o, v + p, i - p);
		ae = i;
		while (ae < e && v[ae] != '/' && v[ae] != '?' && v[ae] != '#') {
			ae++;
		}
		for (j = i; j < ae; j++) {
			if (v[j] == '@') {
				i = j + 1;   /* user:password@ - gone */
			}
		}
		h = i;
		if (h < ae && v[h] == '[') {
			while (h < ae && v[h] != ']') {
				h++;
			}
			if (h < ae) {
				h++;
			}
		} else {
			int colons = 0;   /* host:port - but a bare IPv6 (several colons) is all host */
			for (j = i; j < ae; j++) {
				colons += v[j] == ':';
			}
			while (h < ae && (colons > 1 || v[h] != ':')) {
				h++;
			}
		}
		if ((h - i == 9 && (lsFold(v + i, "localhost") || lsFold(v + i, "127.0.0.1"))) || (h - i == 5 && lsFold(v + i, "[::1]"))) {
			lsPutn(o, v + i, h - i);
		} else if (h > i) {
			lsPuts(o, "<host>");
		}
		lsPutn(o, v + h, ae - h);   /* :port */
		for (j = ae; j < e && v[j] != '?' && v[j] != '#'; j++) {
			lsPutc(o, v[j]);   /* the path */
		}
		if (j < e) {
			lsPutc(o, v[j]);
			lsPuts(o, "<redacted>");
		}
		if (e >= n) {
			break;
		}
		lsPutc(o, ',');
		p = e + 1;
	}
}

static int lsDigitRun(const char *s, int *val)
{
	int n = 0, v = 0;
	while (lsDigit((unsigned char)s[n]) && n < 4) {
		v = v * 10 + (s[n] - '0');
		n++;
	}
	*val = v;
	return (n >= 1 && n <= 3) ? n : 0;
}

/* a dotted quad at s (parts 0-255, nothing numeric either side): its length */
static int lsIpv4At(const char *line, const char *s)
{
	int k, n = 0, v;
	if (s > line && (lsDigit((unsigned char)s[-1]) || s[-1] == '.')) {
		return 0;
	}
	for (k = 0; k < 4; k++) {
		const int d = lsDigitRun(s + n, &v);
		if (d == 0 || v > 255) {
			return 0;
		}
		n += d;
		if (k < 3) {
			if (s[n] != '.') {
				return 0;
			}
			n++;
		}
	}
	if (lsDigit((unsigned char)s[n]) || (s[n] == '.' && lsDigit((unsigned char)s[n + 1]))) {
		return 0;
	}
	return n;
}

/* an IPv6 address at s: hex digits and colons, with "::" or three colons or
 * more, at least 6 characters, no word around it */
static int lsIpv6At(const char *line, const char *s)
{
	int n = 0, colons = 0, dbl = 0, hex = 0;
	if (s > line && (lsAlnum((unsigned char)s[-1]) || s[-1] == ':')) {
		return 0;
	}
	while (lsHex((unsigned char)s[n]) || s[n] == ':') {
		if (s[n] == ':') {
			colons++;
			if (n > 0 && s[n - 1] == ':') {
				dbl = 1;
			}
		} else {
			hex = 1;
		}
		n++;
	}
	if (lsAlnum((unsigned char)s[n]) || !hex || (!dbl && colons < 3) || n < 6) {
		return 0;
	}
	if (s[n] == '.' && lsDigit((unsigned char)s[n + 1])) {   /* ::ffff:1.2.3.4 */
		while (lsDigit((unsigned char)s[n]) || s[n] == '.') {
			n++;
		}
	}
	return n;
}

int portLogSanitize(const char *in, char *out, int cap, const char *home, const char *tag)
{
	struct lsScan sc;
	struct lsOut o;
	int i = 0, k, noip = 0;
	const int hl = (home != 0) ? lsLen(home) : 0;
	if (cap <= 0) {
		return 0;
	}
	o.p = out;
	o.n = 0;
	o.cap = cap;
	sc.nr = 0;
	sc.ovf = 0x7fffffff;
	lsScanPairs(in, &sc);
	lsScanPhrases(in, &sc);
	{	/* the renderer's and the driver's own lines: their dotted numbers are
		 * versions (a driver's "21.30.23.04"), not addresses */
		const char *t = in;
		while (lsSpace((unsigned char)*t)) {
			t++;
		}
		noip = lsFold(t, "GL:") || lsFold(t, "SDL:") || lsFold(t, "ge: video:") || lsFold(t, "ge: sys: gpu");
	}
	while (in[i] && o.n < cap - 1) {
		int n, hit = 0;
		if (i >= sc.ovf) {   /* more masked fields than the table holds: the rest of the line goes */
			lsPuts(&o, "<redacted>");
			while (in[i] && in[i] != '\n') {
				i++;
			}
			if (in[i] == '\n') {
				lsPutc(&o, '\n');
			}
			break;
		}
		for (k = 0; k < sc.nr; k++) {
			/* a <= i: a consumer below (a home folder, a UNC server) may have
			 * jumped over a range's start - the rest of it is still masked */
			if (sc.r[k].a <= i && i < sc.r[k].b) {
				if (sc.r[k].kind == LS_SECRET) {
					lsPuts(&o, "<redacted>");
				} else if (sc.r[k].a == i) {
					lsPutHost(&o, in + sc.r[k].a, sc.r[k].b - sc.r[k].a);
				} else {
					lsPuts(&o, "<host>");
				}
				i = sc.r[k].b;
				hit = 1;
				break;
			}
		}
		if (hit) {
			continue;
		}
		if (hl > 3 && lsFold(in + i, home)) {
			lsPuts(&o, tag);
			i += hl;
			continue;
		}
		{	/* any account's home folder */
			const int drive = lsAlpha((unsigned char)in[i]) && in[i + 1] == ':' && lsFold(in + i + 2, "/users/");
			const int plen = drive ? 9 : lsFold(in + i, "/home/") ? 6 : lsFold(in + i, "/users/") ? 7 : 0;
			if (plen && (i == 0 || !lsAlnum((unsigned char)in[i - 1])) && lsAlnum((unsigned char)in[i + plen])) {
				int e = i + plen;
				while (!lsEol((unsigned char)in[e]) && in[e] != '/' && in[e] != '\\' && in[e] != '"' && e - (i + plen) < 64) {
					e++;
				}
				lsPuts(&o, drive ? "%USERPROFILE%" : "~");
				if (in[e] != '/' && in[e] != '\\') {   /* no separator after the name: the rest of the path goes too */
					while (!lsEol((unsigned char)in[e]) && in[e] != '"' && (drive || !lsSpace((unsigned char)in[e]))) {
						e++;
					}
				}
				i = e;
				continue;
			}
		}
		if (in[i] == '\\' && in[i + 1] == '\\' && lsAlnum((unsigned char)in[i + 2])
			&& (i == 0 || lsSpace((unsigned char)in[i - 1]) || in[i - 1] == '"' || in[i - 1] == '=' || in[i - 1] == '\'')) {
			lsPuts(&o, "\\\\x");   /* a UNC path's server */
			i += 2;
			while (!lsEol((unsigned char)in[i]) && in[i] != '\\' && in[i] != '/' && !lsSpace((unsigned char)in[i])) {
				i++;
			}
			continue;
		}
		if (!noip && !(i >= 8 && (lsFold(in + i - 8, "context ") || lsFold(in + i - 8, "version "))) && (n = lsIpv4At(in, in + i)) > 0) {
			if ((n == 9 && lsFold(in + i, "127.0.0.1")) || (n == 7 && lsFold(in + i, "0.0.0.0"))) {
				lsPutn(&o, in + i, n);
			} else {
				lsPuts(&o, "x.x.x.x");
			}
			i += n;
			continue;
		}
		if ((n = lsIpv6At(in, in + i)) > 0) {
			lsPuts(&o, "x:x::x");
			i += n;
			continue;
		}
		lsPutc(&o, in[i++]);
	}
	out[o.n] = '\0';
	return o.n;
}
