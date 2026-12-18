/*
 * SPDX-License-Identifier: Apache-2.0
 * Copyright CurrentMakers
 *
 * See scan.h.
 */
#include "scan.h"

#include <string.h>

#define DEFAULT_RETRIES 1
#define DEFAULT_PROBE_INTERVAL_MS 10000u

/* now is later than or equal to t, on a wrapping millisecond clock. */
static bool reached(uint32_t now, uint32_t t)
{
	return (int32_t)(now - t) >= 0;
}

void scan_init(struct scan_segment *s)
{
	uint16_t epoch = s->epoch;
	memset(s, 0, sizeof(*s));
	s->epoch = (uint16_t)(epoch + 1);
	s->retries = DEFAULT_RETRIES;
	s->probe_interval_ms = DEFAULT_PROBE_INTERVAL_MS;
}

int scan_add_device(struct scan_segment *s, uint8_t unit, uint32_t resend_after_ms)
{
	if (s->device_count >= SCAN_MAX_DEVICES || unit < 1 || unit > 247) {
		return -1;
	}
	struct scan_device *d = &s->devices[s->device_count];
	memset(d, 0, sizeof(*d));
	d->unit = unit;
	d->resend_after_ms = resend_after_ms;
	return s->device_count++;
}

static bool valid_count(enum scan_table table, uint8_t count, uint8_t max)
{
	return count >= 1 && count <= max && table <= SCAN_HOLDING;
}

int scan_add_item(struct scan_segment *s, uint8_t device, enum scan_table table,
		  uint16_t address, uint8_t count, enum scan_group group)
{
	if (s->item_count >= SCAN_MAX_ITEMS || device >= s->device_count ||
	    !valid_count(table, count, SCAN_MAX_COUNT) || group >= SCAN_GROUPS ||
	    s->value_count + count > SCAN_MAX_VALUES ||
	    (uint32_t)address + count > 0x10000u) {
		return -1;
	}
	struct scan_item *it = &s->items[s->item_count];
	memset(it, 0, sizeof(*it));
	it->device = device;
	it->table = (uint8_t)table;
	it->group = (uint8_t)group;
	it->count = count;
	it->address = address;
	it->value = s->value_count;
	s->value_count += count;
	return s->item_count++;
}

static bool writable(enum scan_table table)
{
	return table == SCAN_COIL || table == SCAN_HOLDING;
}

int scan_add_power_up(struct scan_segment *s, uint8_t device, enum scan_table table,
		      uint16_t address, uint8_t count, const uint16_t *data)
{
	if (s->power_up_count >= SCAN_MAX_POWER_UP || device >= s->device_count ||
	    !writable(table) || !valid_count(table, count, SCAN_MAX_WRITE) ||
	    s->power_up_word_count + count > SCAN_MAX_POWER_UP_WORDS) {
		return -1;
	}
	struct scan_device *d = &s->devices[device];
	/* A device's power-up writes are consecutive entries. */
	if (d->power_up_count > 0 && d->power_up_first + d->power_up_count != s->power_up_count) {
		return -1;
	}
	struct scan_power_up *p = &s->power_up[s->power_up_count];
	p->device = device;
	p->table = (uint8_t)table;
	p->count = count;
	p->address = address;
	p->data = s->power_up_word_count;
	memcpy(&s->power_up_words[p->data], data, count * sizeof(uint16_t));
	s->power_up_word_count += count;
	if (d->power_up_count == 0) {
		d->power_up_first = s->power_up_count;
	}
	d->power_up_count++;
	return s->power_up_count++;
}

void scan_start(struct scan_segment *s, uint32_t now_ms)
{
	for (uint8_t i = 0; i < s->device_count; i++) {
		struct scan_device *d = &s->devices[i];
		d->online = true; /* until it fails to answer */
		d->answered = false;
		d->failures = 0;
		d->need_power_up = d->power_up_count > 0;
		d->power_up_next = 0;
		d->last_ok_ms = now_ms;
		d->next_probe_ms = now_ms;
	}
	memset(s->writes, 0, sizeof(s->writes));
	memset(s->position, 0, sizeof(s->position));
	s->epoch++;
	s->phase = SCAN_HIGH;
	s->retry_pending = false;
}

int scan_write(struct scan_segment *s, uint8_t device, enum scan_table table, uint16_t address,
	       uint8_t count, const uint16_t *data)
{
	if (device >= s->device_count || !writable(table) ||
	    !valid_count(table, count, SCAN_MAX_WRITE)) {
		return -1;
	}
	struct scan_write *free_slot = NULL;
	for (int i = 0; i < SCAN_WRITE_QUEUE; i++) {
		struct scan_write *w = &s->writes[i];
		if (!w->used) {
			if (free_slot == NULL) {
				free_slot = w;
			}
			continue;
		}
		if (w->device == device && w->table == table && w->address == address &&
		    w->count == count) {
			/* Coalesce: only the latest value is sent. */
			memcpy(w->data, data, count * sizeof(uint16_t));
			w->generation++;
			return 0;
		}
	}
	if (free_slot == NULL) {
		return -2;
	}
	free_slot->used = true;
	free_slot->device = device;
	free_slot->table = (uint8_t)table;
	free_slot->count = count;
	free_slot->address = address;
	free_slot->generation = 0;
	free_slot->sequence = s->write_sequence++;
	memcpy(free_slot->data, data, count * sizeof(uint16_t));
	return 0;
}

static void action(struct scan_segment *s, struct scan_action *a, enum scan_kind kind,
		   uint8_t device, uint8_t table, uint16_t address, uint8_t count, uint16_t index)
{
	a->kind = kind;
	a->device = device;
	a->unit = s->devices[device].unit;
	a->table = table;
	a->address = address;
	a->count = count;
	a->index = index;
	a->generation = 0;
	a->epoch = s->epoch;
}

/* The device may be addressed now: online, or offline with a probe due. */
static bool reachable(const struct scan_segment *s, const struct scan_device *d, uint32_t now)
{
	(void)s;
	return d->online || reached(now, d->next_probe_ms);
}

/* Taking a transaction to an offline device is its probe. */
static void probing(const struct scan_segment *s, struct scan_device *d, uint32_t now)
{
	if (!d->online) {
		d->next_probe_ms = now + s->probe_interval_ms;
	}
}

static bool next_power_up(struct scan_segment *s, uint32_t now, struct scan_action *a)
{
	for (uint8_t i = 0; i < s->device_count; i++) {
		struct scan_device *d = &s->devices[i];
		if (!d->need_power_up || !reachable(s, d, now)) {
			continue;
		}
		probing(s, d, now);
		uint16_t e = d->power_up_first + d->power_up_next;
		const struct scan_power_up *p = &s->power_up[e];
		action(s, a, SCAN_POWER_UP, i, p->table, p->address, p->count, e);
		memcpy(a->data, &s->power_up_words[p->data], p->count * sizeof(uint16_t));
		return true;
	}
	return false;
}

static bool next_write(struct scan_segment *s, uint32_t now, struct scan_action *a)
{
	int best = -1;
	for (int i = 0; i < SCAN_WRITE_QUEUE; i++) {
		const struct scan_write *w = &s->writes[i];
		const struct scan_device *d = &s->devices[w->device];
		/* A device's power-up values go before any other write to it. */
		if (!w->used || !reachable(s, d, now) || d->need_power_up) {
			continue;
		}
		if (best < 0 || (int32_t)(w->sequence - s->writes[best].sequence) < 0) {
			best = i;
		}
	}
	if (best < 0) {
		return false;
	}
	const struct scan_write *w = &s->writes[best];
	probing(s, &s->devices[w->device], now);
	action(s, a, SCAN_WRITE, w->device, w->table, w->address, w->count, (uint16_t)best);
	a->generation = w->generation;
	memcpy(a->data, w->data, w->count * sizeof(uint16_t));
	return true;
}

/* The next item of a group from position, or -1 at the end of the list. */
static int find(const struct scan_segment *s, uint8_t group, uint16_t from)
{
	for (uint16_t i = from; i < s->item_count; i++) {
		if (s->items[i].group == group) {
			return i;
		}
	}
	return -1;
}

/* Advances the read cycle by one item: its index, or -1 when every list is
 * empty. */
static int advance(struct scan_segment *s)
{
	for (int guard = 0; guard < 4; guard++) {
		int i;
		switch (s->phase) {
		case SCAN_HIGH:
			i = find(s, SCAN_HIGH, s->position[SCAN_HIGH]);
			if (i >= 0) {
				s->position[SCAN_HIGH] = (uint16_t)(i + 1);
				return i;
			}
			s->position[SCAN_HIGH] = 0;
			s->phase = SCAN_NORMAL;
			break;
		case SCAN_NORMAL:
			i = find(s, SCAN_NORMAL, s->position[SCAN_NORMAL]);
			if (i < 0 && s->position[SCAN_NORMAL] > 0) {
				i = find(s, SCAN_NORMAL, 0); /* (only if items changed) */
			}
			if (i < 0) {
				/* No normal items: the list wraps at once. */
				s->position[SCAN_NORMAL] = 0;
				s->phase = SCAN_LOW;
				break;
			}
			s->position[SCAN_NORMAL] = (uint16_t)(i + 1);
			if (find(s, SCAN_NORMAL, s->position[SCAN_NORMAL]) < 0) {
				s->position[SCAN_NORMAL] = 0; /* all normal items scanned */
				s->phase = SCAN_LOW;
			} else {
				s->phase = SCAN_HIGH;
			}
			return i;
		default: /* SCAN_LOW */
			i = find(s, SCAN_LOW, s->position[SCAN_LOW]);
			if (i < 0) {
				i = find(s, SCAN_LOW, 0);
			}
			s->phase = SCAN_HIGH;
			if (i >= 0) {
				s->position[SCAN_LOW] = (uint16_t)(i + 1);
				return i;
			}
			break;
		}
	}
	return -1;
}

static bool next_read(struct scan_segment *s, uint32_t now, struct scan_action *a)
{
	/* At most one pass over the items plus the group switches. */
	for (uint32_t n = 0; n < (uint32_t)s->item_count + SCAN_GROUPS + 1; n++) {
		int i = advance(s);
		if (i < 0) {
			return false;
		}
		const struct scan_item *it = &s->items[i];
		struct scan_device *d = &s->devices[it->device];
		if (!reachable(s, d, now)) {
			continue; /* skipped: counts as scanned */
		}
		probing(s, d, now);
		action(s, a, SCAN_READ, it->device, it->table, it->address, it->count, (uint16_t)i);
		return true;
	}
	return false;
}

void scan_next(struct scan_segment *s, uint32_t now_ms, struct scan_action *a)
{
	if (s->retry_pending) {
		*a = s->retry;
		s->retry_pending = false;
		return;
	}
	s->attempt = 0;
	if (next_power_up(s, now_ms, a) || next_write(s, now_ms, a) || next_read(s, now_ms, a)) {
		return;
	}
	a->kind = SCAN_IDLE;
}

static void mark_changed(struct scan_segment *s, uint16_t item)
{
	s->changed[item / 32] |= 1u << (item % 32);
}

static void answered(struct scan_segment *s, struct scan_device *d, uint32_t now)
{
	if (!d->online) {
		d->online = true;
		d->status_changed = 1;
	}
	/* Back after an outage longer than the resend time: it may have been
	 * power-cycled, so its power-up values go out again. */
	if (d->power_up_count > 0 && d->failures > 0 &&
	    now - d->last_ok_ms > d->resend_after_ms) {
		d->need_power_up = true;
		d->power_up_next = 0;
	}
	d->failures = 0;
	d->answered = true;
	d->last_ok_ms = now;
	(void)s;
}

static void write_finished(struct scan_segment *s, const struct scan_action *a)
{
	struct scan_write *w = &s->writes[a->index];
	if (w->used && w->generation == a->generation) {
		w->used = false;
	}
	/* Otherwise a newer value came meanwhile: it stays queued. */
}

static void power_up_finished(struct scan_device *d)
{
	if (++d->power_up_next >= d->power_up_count) {
		d->need_power_up = false;
		d->power_up_next = 0;
	}
}

void scan_done(struct scan_segment *s, const struct scan_action *a, enum scan_result result,
	       uint8_t code, const uint16_t *data, uint32_t now_ms)
{
	if (a->kind == SCAN_IDLE || a->epoch != s->epoch || a->device >= s->device_count ||
	    (a->kind == SCAN_READ && a->index >= s->item_count)) {
		return; /* from before the table was cleared or restarted */
	}
	struct scan_device *d = &s->devices[a->device];
	s->transactions++;

	if (result == SCAN_FAILED) {
		s->failures++;
		if (d->failures < 255) {
			d->failures++;
		}
		if (d->online && s->attempt < s->retries) {
			s->attempt++;
			s->retry = *a;
			s->retry_pending = true;
			return;
		}
		if (d->online) {
			d->online = false;
			d->status_changed = 1;
			d->next_probe_ms = now_ms + s->probe_interval_ms;
		}
		/* A failed write stays queued, a failed power-up write stays
		 * pending: both go out when the device is back. */
		return;
	}

	answered(s, d, now_ms);
	if (result == SCAN_EXCEPTION) {
		s->exceptions++;
	}
	switch (a->kind) {
	case SCAN_READ: {
		struct scan_item *it = &s->items[a->index];
		uint8_t exception = result == SCAN_EXCEPTION ? code : 0;
		bool changed = !it->read || it->exception != exception;
		if (result == SCAN_OK) {
			uint16_t *v = &s->values[it->value];
			if (memcmp(v, data, it->count * sizeof(uint16_t)) != 0) {
				memcpy(v, data, it->count * sizeof(uint16_t));
				changed = true;
			}
		}
		it->exception = exception;
		it->read = true;
		if (changed) {
			mark_changed(s, a->index);
		}
		break;
	}
	case SCAN_WRITE:
		/* An exception is final too: repeating it would not help. */
		write_finished(s, a);
		break;
	case SCAN_POWER_UP:
		power_up_finished(d);
		break;
	default:
		break;
	}
}

int scan_take_changed(struct scan_segment *s)
{
	for (uint16_t w = 0; w < (s->item_count + 31) / 32; w++) {
		if (s->changed[w] != 0) {
			int bit = __builtin_ctz(s->changed[w]);
			s->changed[w] &= ~(1u << bit);
			return w * 32 + bit;
		}
	}
	return -1;
}

int scan_next_changed(const struct scan_segment *s, uint16_t from)
{
	for (uint16_t i = from; i < s->item_count; i++) {
		if (s->changed[i / 32] & (1u << (i % 32))) {
			return i;
		}
	}
	return -1;
}

void scan_clear_changed(struct scan_segment *s, uint16_t item)
{
	if (item < SCAN_MAX_ITEMS) {
		s->changed[item / 32] &= ~(1u << (item % 32));
	}
}
