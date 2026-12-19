#include "stdafx.h"
#include "FileCRC32.h"

void getFileCrc32(IReader* F, pcstr filePath, u32& outCrc, bool parseIncludes)
{
    CHECK_OR_EXIT(F && F->length() <= UINT32_MAX, "Invalid reader for whole-file CRC32");
    outCrc = crc32(F->begin(), static_cast<u32>(F->length()), outCrc);
    string4096 str;
    if (parseIncludes)
    {
        F->rewind();
        while (!F->eof())
        {
            F->r_string(str, sizeof str);
            _Trim(str);
            if (str[0] && _Trim(str)[0] == '#' && strstr(str, "#include")) // handle includes
            {
                string_path inc_name;
                R_ASSERT(filePath && filePath[0]);
                if (_GetItem(str, 1, inc_name, '"'))
                {
                    xr_strlwr(inc_name);
                    string_path fn;
                    strconcat(sizeof fn, fn, filePath, inc_name);
                    const xr_string inc_path = EFS_Utils::ExtractFilePath(fn);
                    IReader* I = FS.r_open(fn);
                    R_ASSERT3(I, "Can't find include file:", inc_name);
                    addFileCrc32(I, inc_path.c_str(), outCrc, true);
                    FS.r_close(I);
                }
            }
        }
    }
}

void addFileCrc32(IReader* F, pcstr filePath, u32& outCrc, bool parseIncludes)
{
    u32 fileCrc = 0;
    getFileCrc32(F, filePath, fileCrc, parseIncludes);
    outCrc += fileCrc;
}
