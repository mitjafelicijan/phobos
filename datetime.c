#define _GNU_SOURCE

#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"

#include "common.h"

static int read_num(const char **p, int digits, int *out) {
	int v = 0;
	for (int i = 0; i < digits; i++) {
		if (!isdigit((unsigned char)(*p)[i])) return 0;
		v = v * 10 + ((*p)[i] - '0');
	}
	*out = v;
	*p += digits;
	return 1;
}

static const char *parse_iso(const char *s, time_t *out) {
	const char *p = s;
	int year = 0, mon = 0, day = 0, hour = 0, min = 0, sec = 0, off_h = 0, off_m = 0, sign = 0;

	if (!read_num(&p, 4, &year) || *p != '-') return "invalid date";
	p++;
	if (!read_num(&p, 2, &mon) || *p != '-') return "invalid date";
	p++;
	if (!read_num(&p, 2, &day)) return "invalid date";
	if (*p == 'T' || *p == ' ') {
		p++;
		if (!read_num(&p, 2, &hour) || *p != ':') return "invalid time";
		p++;
		if (!read_num(&p, 2, &min)) return "invalid time";
		if (*p == ':') {
			p++;
			if (!read_num(&p, 2, &sec)) return "invalid time";
		}
	}
	if (*p == 'Z') {
		p++;
	} else if (*p == '+' || *p == '-') {
		sign = *p == '-' ? -1 : 1;
		p++;
		if (!read_num(&p, 2, &off_h)) return "invalid offset";
		if (*p == ':') p++;
		if (!read_num(&p, 2, &off_m)) return "invalid offset";
	}
	if (*p != '\0') return "unexpected text after date";
	if (mon < 1 || mon > 12 || hour > 23 || min > 59 || sec > 59 || off_h > 23 || off_m > 59) {
		return "value out of range";
	}

	struct tm tm = {0};
	tm.tm_year = year - 1900;
	tm.tm_mon = mon - 1;
	tm.tm_mday = day;
	tm.tm_hour = hour;
	tm.tm_min = min;
	tm.tm_sec = sec;
	time_t t = timegm(&tm);
	if (tm.tm_mon != mon - 1 || tm.tm_mday != day) return "value out of range";
	*out = t - sign * (off_h * 3600 + off_m * 60);
	return NULL;
}

static const char *parse_fmt(const char *s, const char *fmt, time_t *out) {
	struct tm tm = {0};
	const char *end = strptime(s, fmt, &tm);
	if (!end || *end != '\0') return "does not match format";
	long offset = tm.tm_gmtoff;
	*out = timegm(&tm) - offset;
	return NULL;
}

static int l_parse(lua_State *L) {
	const char *s = luaL_checkstring(L, 1);
	const char *fmt = luaL_optstring(L, 2, NULL);
	time_t t = 0;
	const char *err = fmt ? parse_fmt(s, fmt, &t) : parse_iso(s, &t);
	if (err) {
		lua_pushnil(L);
		lua_pushfstring(L, "%s: %s", s, err);
		return 2;
	}
	lua_pushinteger(L, (lua_Integer)t);
	return 1;
}

static int l_format(lua_State *L) {
	lua_Integer epoch = luaL_checkinteger(L, 1);
	const char *fmt = luaL_checkstring(L, 2);
	int local = lua_toboolean(L, 3);
	time_t t = (time_t)epoch;
	struct tm tm;
	char buf[512];
	if (!(local ? localtime_r(&t, &tm) : gmtime_r(&t, &tm))) {
		lua_pushnil(L);
		lua_pushliteral(L, "time out of range");
		return 2;
	}
	size_t n = strftime(buf, sizeof buf, fmt, &tm);
	if (n == 0 && *fmt != '\0') {
		lua_pushnil(L);
		lua_pushliteral(L, "invalid format or result too long");
		return 2;
	}
	lua_pushlstring(L, buf, n);
	return 1;
}

static int l_now(lua_State *L) {
	lua_pushinteger(L, (lua_Integer)time(NULL));
	return 1;
}

static const char *relative(long long s, char *buf, size_t len) {
	if (s < 45) return "a few seconds";
	if (s < 90) return "a minute";
	if (s < 2700) {
		snprintf(buf, len, "%lld minutes", (s + 30) / 60);
		return buf;
	}
	if (s < 5400) return "an hour";
	if (s < 79200) {
		snprintf(buf, len, "%lld hours", (s + 1800) / 3600);
		return buf;
	}
	if (s < 129600) return "a day";
	if (s < 2246400) {
		snprintf(buf, len, "%lld days", (s + 43200) / 86400);
		return buf;
	}
	if (s < 3888000) return "a month";
	if (s < 27648000) {
		snprintf(buf, len, "%lld months", (s + 1296000) / 2592000);
		return buf;
	}
	if (s < 47304000) return "a year";
	snprintf(buf, len, "%lld years", (s + 15768000) / 31536000);
	return buf;
}

static int l_timeago(lua_State *L) {
	lua_Integer epoch = luaL_checkinteger(L, 1);
	lua_Integer ref = luaL_optinteger(L, 2, (lua_Integer)time(NULL));
	long long diff = (long long)ref - (long long)epoch;
	int future = diff < 0;
	char num[32];
	const char *text = relative(future ? -diff : diff, num, sizeof num);
	lua_pushfstring(L, future ? "in %s" : "%s ago", text);
	return 1;
}

static const luaL_Reg datetime_funcs[] = {
	{ "parse", l_parse },
	{ "format", l_format },
	{ "now", l_now },
	{ "timeago", l_timeago },
	{ NULL, NULL },
};

void open_datetime(lua_State *L) {
	luaL_newlib(L, datetime_funcs);
	lua_setglobal(L, "datetime");
}
