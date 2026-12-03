// SPDX-License-Identifier: MIT
// Copyright 2026 by Tommi Rantala <tt.rantala@gmail.com>

/*
 * LD_PRELOAD allocation tracker for sortstring.
 *
 * Hooks malloc/calloc/realloc/free and the glibc aligned allocation APIs, and
 * accumulates bytes allocated, bytes-in-use, peak, and per-API call counts
 * ONLY between sortalloc_enable() and sortalloc_disable() calls. This
 * attributes allocations to the actual sorting routine, excluding
 * setup/input-loading.
 *
 * Build: shared library, linked with libdl and pthreads. Glibc only (uses
 * malloc_usable_size).
 *
 * Use:
 *   LD_PRELOAD=./libsortalloc.so ./sortstring --alloc-stats=FILE alg input
 *
 * sortstring looks up sortalloc_{enable,disable,dump} at runtime.
 *
 * Limitations:
 *   - Sizes come from malloc_usable_size, so totals reflect actual
 *     heap-resident bytes (a bit larger than requested).
 *   - Realloc calls are counted independently of their result. Byte totals
 *     count increases in tracked size, including new storage when realloc
 *     moves a pre-existing allocation.
 *   - Before resolving the next allocator at startup, the hooks call glibc
 *     directly and skip tracking.
 */
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <inttypes.h>
#include <malloc.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* These glibc entry points also work during the interposer's initialization. */
extern void *__libc_malloc(size_t);
extern void *__libc_calloc(size_t, size_t);
extern void *__libc_realloc(void *, size_t);
extern void __libc_free(void *);
extern void *__libc_memalign(size_t, size_t);
extern void *__libc_valloc(size_t);
extern void *__libc_pvalloc(size_t);

static _Atomic bool allocator_ready;
static void *(*real_malloc)(size_t);
static void *(*real_calloc)(size_t, size_t);
static void *(*real_realloc)(void *, size_t);
static void  (*real_free)(void *);
static int   (*real_posix_memalign)(void **, size_t, size_t);
static void *(*real_aligned_alloc)(size_t, size_t);
static void *(*real_memalign)(size_t, size_t);
static void *(*real_valloc)(size_t);
static void *(*real_pvalloc)(size_t);

struct allocation_stats {
	uint64_t in_use;
	uint64_t peak;
	uint64_t total_bytes;
	uint64_t calls_malloc;
	uint64_t calls_calloc;
	uint64_t calls_realloc;
	uint64_t calls_free;
	uint64_t calls_aligned;
};

struct tracked_block {
	uintptr_t address;
	size_t bytes;
};

static _Atomic bool enabled;
static pthread_mutex_t tracking_lock = PTHREAD_MUTEX_INITIALIZER;
static struct allocation_stats stats;
static struct tracked_block *blocks;
static size_t block_capacity;
static size_t block_count;
static bool tracking_failed;

__attribute__((constructor))
static void sortalloc_init(void)
{
	real_malloc         = dlsym(RTLD_NEXT, "malloc");
	real_calloc         = dlsym(RTLD_NEXT, "calloc");
	real_realloc        = dlsym(RTLD_NEXT, "realloc");
	real_free           = dlsym(RTLD_NEXT, "free");
	real_posix_memalign = dlsym(RTLD_NEXT, "posix_memalign");
	real_aligned_alloc  = dlsym(RTLD_NEXT, "aligned_alloc");
	real_memalign       = dlsym(RTLD_NEXT, "memalign");
	real_valloc         = dlsym(RTLD_NEXT, "valloc");
	real_pvalloc        = dlsym(RTLD_NEXT, "pvalloc");
	atomic_store_explicit(&allocator_ready, true, memory_order_release);
}

static bool
allocator_initialized(void)
{
	return atomic_load_explicit(&allocator_ready, memory_order_acquire);
}

static bool
lock_tracking(void)
{
	if (!atomic_load_explicit(&enabled, memory_order_acquire))
		return false;
	pthread_mutex_lock(&tracking_lock);
	if (atomic_load_explicit(&enabled, memory_order_relaxed))
		return true;
	pthread_mutex_unlock(&tracking_lock);
	return false;
}

static size_t
block_slot(const struct tracked_block *table, size_t capacity, uintptr_t address)
{
	uint64_t hash = (uint64_t)address >> 4;
	hash ^= hash >> 33;
	hash *= UINT64_C(0xff51afd7ed558ccd);
	hash ^= hash >> 33;
	size_t slot = (size_t)hash & (capacity - 1);
	while (table[slot].address && table[slot].address != address)
		slot = (slot + 1) & (capacity - 1);
	return slot;
}

static bool
grow_blocks(void)
{
	if (block_capacity > SIZE_MAX / sizeof(*blocks) / 2)
		return false;
	size_t capacity = block_capacity ? block_capacity * 2 : 256;
	struct tracked_block *table = real_calloc(capacity, sizeof(*table));
	if (!table)
		return false;
	for (size_t i = 0; i < block_capacity; ++i) {
		if (blocks[i].address)
			table[block_slot(table, capacity, blocks[i].address)] = blocks[i];
	}
	real_free(blocks);
	blocks = table;
	block_capacity = capacity;
	return true;
}

static size_t
take_tracked_bytes(uintptr_t address)
{
	if (!address || !block_count)
		return 0;
	size_t slot = block_slot(blocks, block_capacity, address);
	if (!blocks[slot].address)
		return 0;
	size_t bytes = blocks[slot].bytes;
	blocks[slot].address = 0;
	--block_count;

	// Reinsert the following probe cluster so lookups can cross the gap.
	for (size_t i = (slot + 1) & (block_capacity - 1); blocks[i].address;
	     i = (i + 1) & (block_capacity - 1)) {
		struct tracked_block block = blocks[i];
		blocks[i].address = 0;
		blocks[block_slot(blocks, block_capacity, block.address)] = block;
	}
	return bytes;
}

static void
record_resize(size_t old_bytes, uintptr_t address, size_t new_bytes)
{
	if (new_bytes) {
		if (block_count == block_capacity / 2 && !grow_blocks()) {
			tracking_failed = true;
			new_bytes = 0;
		} else {
			size_t slot = block_slot(blocks, block_capacity, address);
			blocks[slot] = (struct tracked_block){address, new_bytes};
			++block_count;
		}
	}
	stats.in_use -= old_bytes;
	stats.in_use += new_bytes;
	if (new_bytes > old_bytes)
		stats.total_bytes += new_bytes - old_bytes;
	if (stats.in_use > stats.peak)
		stats.peak = stats.in_use;
}

static void
track_alloc(uint64_t *call_counter, void *p)
{
	int saved_errno = errno;
	if (!lock_tracking())
		return;
	++*call_counter;
	if (p)
		record_resize(0, (uintptr_t)p, malloc_usable_size(p));
	pthread_mutex_unlock(&tracking_lock);
	errno = saved_errno;
}

void *
malloc(size_t sz)
{
	if (!allocator_initialized())
		return __libc_malloc(sz);
	void *p = real_malloc(sz);
	if (p)
		track_alloc(&stats.calls_malloc, p);
	return p;
}

void *
calloc(size_t n, size_t sz)
{
	if (!allocator_initialized())
		return __libc_calloc(n, sz);
	void *p = real_calloc(n, sz);
	if (p)
		track_alloc(&stats.calls_calloc, p);
	return p;
}

void *
realloc(void *p, size_t sz)
{
	if (!allocator_initialized())
		return __libc_realloc(p, sz);
	if (!lock_tracking())
		return real_realloc(p, sz);

	++stats.calls_realloc;
	uintptr_t old_address = (uintptr_t)p;
	size_t old_size = p ? malloc_usable_size(p) : 0;
	void *np = real_realloc(p, sz);
	int saved_errno = errno;
	if (np) {
		size_t old_bytes = take_tracked_bytes(old_address);
		uintptr_t new_address = (uintptr_t)np;
		// An in-place resize can keep bytes allocated before this window.
		size_t inherited = new_address == old_address ? old_size - old_bytes : 0;
		size_t new_size = malloc_usable_size(np);
		size_t new_bytes = new_size > inherited ? new_size - inherited : 0;
		record_resize(old_bytes, new_address, new_bytes);
	} else if (old_address && sz == 0) {
		// glibc frees the original allocation in this case.
		stats.in_use -= take_tracked_bytes(old_address);
	}
	pthread_mutex_unlock(&tracking_lock);
	errno = saved_errno;
	return np;
}

void
free(void *p)
{
	if (!p)
		return;
	if (!allocator_initialized()) {
		__libc_free(p);
		return;
	}
	if (lock_tracking()) {
		++stats.calls_free;
		stats.in_use -= take_tracked_bytes((uintptr_t)p);
		pthread_mutex_unlock(&tracking_lock);
	}
	real_free(p);
}

static int
startup_posix_memalign(void **pp, size_t align, size_t sz)
{
	if (align < sizeof(void *) || (align & (align - 1)))
		return EINVAL;
	int saved_errno = errno;
	void *p = __libc_memalign(align, sz);
	errno = saved_errno;
	if (!p)
		return ENOMEM;
	*pp = p;
	return 0;
}

int
posix_memalign(void **pp, size_t align, size_t sz)
{
	if (!allocator_initialized())
		return startup_posix_memalign(pp, align, sz);
	int ret = real_posix_memalign(pp, align, sz);
	if (ret == 0 && *pp)
		track_alloc(&stats.calls_aligned, *pp);
	return ret;
}

void *
aligned_alloc(size_t align, size_t sz)
{
	if (!allocator_initialized())
		return __libc_memalign(align, sz);
	void *p = real_aligned_alloc(align, sz);
	if (p)
		track_alloc(&stats.calls_aligned, p);
	return p;
}

void *
memalign(size_t align, size_t sz)
{
	if (!allocator_initialized())
		return __libc_memalign(align, sz);
	void *p = real_memalign(align, sz);
	if (p)
		track_alloc(&stats.calls_aligned, p);
	return p;
}

void *
valloc(size_t sz)
{
	if (!allocator_initialized())
		return __libc_valloc(sz);
	void *p = real_valloc(sz);
	if (p)
		track_alloc(&stats.calls_aligned, p);
	return p;
}

void *
pvalloc(size_t sz)
{
	if (!allocator_initialized())
		return __libc_pvalloc(sz);
	void *p = real_pvalloc(sz);
	if (p)
		track_alloc(&stats.calls_aligned, p);
	return p;
}

static void
clear_blocks(void)
{
	if (blocks)
		real_free(blocks);
	blocks = NULL;
	block_capacity = 0;
	block_count = 0;
}

__attribute__((visibility("default")))
void
sortalloc_enable(void)
{
	pthread_mutex_lock(&tracking_lock);
	clear_blocks();
	stats = (struct allocation_stats){0};
	tracking_failed = false;
	atomic_store_explicit(&enabled, true, memory_order_release);
	pthread_mutex_unlock(&tracking_lock);
}

__attribute__((visibility("default")))
void
sortalloc_disable(void)
{
	pthread_mutex_lock(&tracking_lock);
	atomic_store_explicit(&enabled, false, memory_order_release);
	clear_blocks();
	pthread_mutex_unlock(&tracking_lock);
}

__attribute__((visibility("default")))
int
sortalloc_dump(const char *path)
{
	pthread_mutex_lock(&tracking_lock);
	struct allocation_stats snapshot = stats;
	bool failed = tracking_failed;
	pthread_mutex_unlock(&tracking_lock);
	if (failed) {
		fputs("ERROR: unable to track all allocations\n", stderr);
		return 1;
	}
	FILE *fp = fopen(path, "w");
	if (!fp) {
		fprintf(stderr, "ERROR: unable to open allocation stats '%s': %s\n",
		        path, strerror(errno));
		return 1;
	}
	int written = fprintf(fp,
		"{\n"
		"  \"bytes_peak\": %" PRIu64 ",\n"
		"  \"bytes_in_use_at_end\": %" PRIu64 ",\n"
		"  \"bytes_total\": %" PRIu64 ",\n"
		"  \"calls_malloc\": %" PRIu64 ",\n"
		"  \"calls_calloc\": %" PRIu64 ",\n"
		"  \"calls_realloc\": %" PRIu64 ",\n"
		"  \"calls_free\": %" PRIu64 ",\n"
		"  \"calls_aligned\": %" PRIu64 "\n"
		"}\n",
		snapshot.peak,
		snapshot.in_use,
		snapshot.total_bytes,
		snapshot.calls_malloc,
		snapshot.calls_calloc,
		snapshot.calls_realloc,
		snapshot.calls_free,
		snapshot.calls_aligned);
	int write_errno = errno;
	int closed = fclose(fp);
	if (written < 0 || closed == EOF) {
		fprintf(stderr, "ERROR: unable to write allocation stats '%s': %s\n",
		        path, strerror(written < 0 ? write_errno : errno));
		return 1;
	}
	return 0;
}
