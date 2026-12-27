#include "xr_alloc.h"
#include "lua.h"
#include "lj_def.h"
#include "lj_arch.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef long (*PNTAVM)(HANDLE handle, void **addr, ULONG zbits,
		       size_t *size, ULONG alloctype, ULONG prot);
extern PNTAVM ntavm;
/* Number of top bits of the lower 32 bits of an address that must be zero.
** Apparently 0 gives us full 64 bit addresses and 1 gives us the lower 2GB.
*/
#define NTAVM_ZEROBITS		1

#define MAX_SIZE_T		(~(size_t)0)
#define MFAIL			((void *)(MAX_SIZE_T))

#define CHUNK_SIZE (64 * 1024)
#define CHUNK_COUNT 16384

#define CHUNKS_FROM_SIZE(x) ((x + CHUNK_SIZE - 1) / CHUNK_SIZE)

static int inited = 0;
static unsigned reserve_status;
void* g_heap;
char g_heapMap[CHUNK_COUNT + 1];
char* g_firstFreeChunk;
char* find_free(int size);

//#define DEBUG_MEM
#ifdef DEBUG_MEM
static char buf[100];
void dump_map(void* ptr, size_t size, char c);
#endif

void XR_INIT()
{
	if (inited)
		return;
	g_heap = NULL;
	size_t size = CHUNK_SIZE * CHUNK_COUNT;
	long st = ntavm ? ntavm(INVALID_HANDLE_VALUE, &g_heap, NTAVM_ZEROBITS, &size,
	                MEM_RESERVE|MEM_COMMIT, PAGE_READWRITE) : (long)0xC0000001L;
	reserve_status = (unsigned)st;
	if (st != 0 || g_heap == NULL) {
		/* Reservation failed: mark every chunk unusable so XR_MMAP fails cleanly
		** (LuaJIT reports "not enough memory") instead of handing out NULL-based pointers. */
		int k;
		g_heap = NULL;
		for (k = 0; k < CHUNK_COUNT; k++)
			g_heapMap[k] = 'z';
		g_heapMap[CHUNK_COUNT] = 0;
		g_firstFreeChunk = NULL;
		inited = 1;
		return;
	}

	for (int i = 0; i < CHUNK_COUNT; i++)
		g_heapMap[i] = 'x';
	g_heapMap[CHUNK_COUNT] = 0;
	g_firstFreeChunk = g_heapMap;

#ifdef DEBUG_MEM	
	sprintf(buf, "XR_INIT create_block %p result=%X\r\n", g_heap, st);
	OutputDebugString(buf);
#endif
	inited = 1;
}

/* Inspect the existing map only on failure; no allocation or GC is performed. */
void XR_MEMORY_ERROR_POOL_INFO(struct lua_XRayMemoryError* info)
{
	size_t used = 0, run = 0, largest = 0;
	unsigned invalid = 0;
	int i;
	info->pool_base = g_heap;
	info->pool_reserve_status = reserve_status;
	if (!inited || !g_heap)
		return;
	for (i = 0; i < CHUNK_COUNT; ++i) {
		if (g_heapMap[i] == 'x') {
			if (++run > largest) largest = run;
		} else {
			run = 0;
			if (g_heapMap[i] == 'a') ++used;
			else ++invalid;
		}
	}
	info->pool_reserved = (size_t)CHUNK_COUNT * CHUNK_SIZE;
	info->pool_used = used * CHUNK_SIZE;
	info->pool_largest_free = largest * CHUNK_SIZE;
	info->pool_invalid_chunks = invalid;
}

void* XR_MMAP(size_t size)
{
#ifdef DEBUG_MEM
	sprintf(buf, "XR_MMAP(%Iu)", size);
	OutputDebugString(buf);
#endif
	int chunks;
	char* s;
	if (!g_heap || size == 0 || size > (size_t)CHUNK_SIZE * CHUNK_COUNT)
		return MFAIL;
	chunks = CHUNKS_FROM_SIZE(size);
	s = find_free(chunks);
	void* ptr = MFAIL;
	if (s != NULL) {
		ptr = (char*)g_heap + CHUNK_SIZE * (s - g_heapMap);
		for (int i = 0; i < chunks; i++)
			s[i] = 'a';
		if (s == g_firstFreeChunk)
			g_firstFreeChunk = find_free(1);
	}
#ifdef DEBUG_MEM
	sprintf(buf, " ptr=%p chunks %d\r\n", ptr, chunks);
	OutputDebugString(buf);
	dump_map(ptr, size, 'U');
#endif
	return ptr;
}

// Судя по комментарию к CALL_MUNMAP, луаджит может объединять выделенные ему чанки
// и освобождать их как один. Надеюсь он не слепит вместе чанки из разных пулов
void XR_DESTROY(void* ptr, size_t size)
{
#ifdef DEBUG_MEM
	sprintf(buf, "XR_DESTROY(ptr=%p, size=%Iu)", ptr, size);
	OutputDebugString(buf);
#endif
	char* s;
	int count;
	if (!g_heap || (char*)ptr < (char*)g_heap ||
	    (char*)ptr >= (char*)g_heap + (size_t)CHUNK_SIZE * CHUNK_COUNT)
		return;
	s = g_heapMap + ((char*)ptr - (char*)g_heap) / CHUNK_SIZE;
	count = CHUNKS_FROM_SIZE(size);
	if (s + count > g_heapMap + CHUNK_COUNT)
		count = (int)((g_heapMap + CHUNK_COUNT) - s);
	for (int i = 0; i < count; i++)
		s[i] = 'x';
	if (s < g_firstFreeChunk || !g_firstFreeChunk)
		g_firstFreeChunk = s;
#ifdef DEBUG_MEM	
	dump_map(ptr, size, 'X');
#endif
}

// Находит подряд идущие свободные чанки количеством size, начиная с первого свободного
// Возвращает указатель на группу из heapMap или NULL, если найти не удалось
char* find_free(int size)
{
	char* p = g_firstFreeChunk;
	if (!p) return NULL;

	int count = 0;
	while (*p != '\0') {
		if (*p == 'x')
			count++;
		else
			count = 0;
		p++;
		if (count >= size)
			return p - count;
	}
	return NULL;
}

void XR_EARLY_INIT()
{
	ntavm = (PNTAVM)GetProcAddress(GetModuleHandleA("ntdll.dll"),
	                               "NtAllocateVirtualMemory");
	XR_INIT();
}

static 	char temp[1025];
void dump_map(void* ptr, size_t size, char c)
{
#ifdef DEBUG_MEM
	OutputDebugString("heap:\r\n|-------|-------|-------|-------|-------|-------|-------|-------|-------|-------|-------|-------|-------|-------|-------|-------\r\n");
	strcpy(temp, g_heapMap);
	char *cur = temp + ((char*)ptr - (char*)g_heap) / CHUNK_SIZE;
	for (int i = 0; i < size / CHUNK_SIZE; i++)
		cur[i] = c;
	
	for (int i = 0; i < 8; i++)
	{
		char a = temp[i * 128 + 128];
		temp[i * 128 + 128] = '\0';
		OutputDebugString(temp + i * 128);
		temp[i * 128 + 128] = a;
		OutputDebugString("\r\n");
	}
	OutputDebugString("--------------------------------------------------------------------------------------------------------------------------------\r\n");
#endif
}
