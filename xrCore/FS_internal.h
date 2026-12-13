#ifndef FS_internalH
#define FS_internalH
#pragma once

#include "lzhuf.h"
#include <io.h>
#include <fcntl.h>
#include <sys\stat.h>
#include <share.h>

void* FileDownload(LPCSTR fn, u32* pdwSize = NULL);
void FileCompress(const char* fn, const char* sign, void* data, u32 size);
void* FileDecompress(const char* fn, const char* sign, u32* size = NULL);

class CFileWriter : public IWriter
{
private:
	FILE* hf;
public:
	CFileWriter(const char* name, bool exclusive)
	{
		R_ASSERT(name && name[0]);
		fName = name;
		VerifyPath(fName.c_str());
		hf = nullptr;

		if (exclusive)
		{
			int handle = _sopen(fName.c_str(), _O_WRONLY | _O_TRUNC | _O_CREAT | _O_BINARY, SH_DENYWR, _S_IREAD | _S_IWRITE);
			if (handle != -1)
			{
				hf = _fdopen(handle, "wb");
			}
			else
			{
				Msg("!Can't create exclusive file: '%s'. Error: '%s'.", fName.c_str(), strerror(errno));
			}
		}
		
		if (!hf)
		{
			hf = fopen(fName.c_str(), "wb");
			if (!hf)
			{
				Msg("!Can't open file for writing: '%s'. Error: '%s'.", fName.c_str(), strerror(errno));
			}
		}
	}

	virtual ~CFileWriter()
	{
		if (hf)
		{
			fclose(hf);
			hf = nullptr;

			// release RO attrib
			DWORD dwAttr = GetFileAttributes(fName.c_str());
			if ((dwAttr != u32(-1)) && (dwAttr & FILE_ATTRIBUTE_READONLY))
			{
				dwAttr &= ~FILE_ATTRIBUTE_READONLY;
				SetFileAttributes(fName.c_str(), dwAttr);
			}
		}
	}

	// kernel
	virtual void w(const void* _ptr, u32 count)
	{
		if (!hf || !count || !_ptr)
		{
			if (!_ptr && count > 0)
			{
				Msg("! ERROR: CFileWriter::w: attempt to write NULL buffer of size %u to file '%s'", count, fName.c_str());
			}
			return;
		}

		const u32 mb_sz = 0x1000000;
		const u8* ptr = (const u8*)_ptr;
		int req_size;

		for (req_size = count; req_size > mb_sz; req_size -= mb_sz, ptr += mb_sz)
		{
			size_t W = fwrite(ptr, mb_sz, 1, hf);
			if (W != 1)
			{
				Msg("! ERROR: CFileWriter::w: failed to write block (%u bytes) to file '%s'. Errno: %s", mb_sz, fName.c_str(), strerror(errno));
				R_ASSERT3(W == 1, "Can't write mem block to file. Disk maybe full.", fName.c_str());
			}
		}

		if (req_size > 0)
		{
			size_t W = fwrite(ptr, req_size, 1, hf);
			if (W != 1)
			{
				Msg("! ERROR: CFileWriter::w: failed to write block (%d bytes) to file '%s'. Errno: %s", req_size, fName.c_str(), strerror(errno));
				R_ASSERT3(W == 1, "Can't write mem block to file. Disk maybe full.", fName.c_str());
			}
		}
	};

	virtual void seek(u32 pos) { if (hf) fseek(hf, pos, SEEK_SET); };
	virtual u32 tell() { return hf ? ftell(hf) : 0; };
	virtual bool valid() { return (hf != nullptr); }
	virtual void flush() { if (hf) fflush(hf); };
};

// It automatically frees memory after destruction
class CTempReader : public IReader
{
public:
	CTempReader(void* _data, int _size, int _iterpos) : IReader(_data, _size, _iterpos)
	{
	}

	virtual ~CTempReader();
};

class CPackReader : public IReader
{
	void* base_address;
public:
	CPackReader(void* _base, void* _data, int _size) : IReader(_data, _size) { base_address = _base; }
	virtual ~CPackReader();
};

class XRCORE_API CFileReader : public IReader
{
public:
	CFileReader(const char* name);
	virtual ~CFileReader();
};

class CCompressedReader : public IReader
{
public:
	CCompressedReader(const char* name, const char* sign);
	virtual ~CCompressedReader();
};

class CVirtualFileReader : public IReader
{
private:
	void *hSrcFile, *hSrcMap;
public:
	CVirtualFileReader(const char* cFileName);
	virtual ~CVirtualFileReader();
};

#endif
