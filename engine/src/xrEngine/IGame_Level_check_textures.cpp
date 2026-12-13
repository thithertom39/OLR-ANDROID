#include "stdafx.h"

#include "IGame_Level.h"

void IGame_Level::LL_CheckTextures()
{
    u64 m_base = 0, m_lmaps = 0;
    u32 c_base = 0, c_lmaps = 0;
    GEnv.Render->ResourcesGetMemoryUsage(m_base, c_base, m_lmaps, c_lmaps);
    Msg("* t-report - base: %u, %llu K", c_base, static_cast<unsigned long long>(m_base / 1024));
    Msg("* t-report - lmap: %u, %llu K", c_lmaps, static_cast<unsigned long long>(m_lmaps / 1024));
    if (m_base > 64 * 1024 * 1024 || c_base > 400)
    {
        // pcstr msg = "Too many base-textures (limit: 400 textures or 64M).\n        Reduce number of textures
        // (better) or their resolution (worse).";
        // Msg ("***FATAL***: %s",msg);
    }
    if (m_lmaps > 32 * 1024 * 1024 || c_lmaps > 8)
    {
#ifdef DEBUG
        pcstr msg =
            "Too many lmap-textures (limit: 8 textures or 32M).\n        Reduce pixel density (worse) or use more "
            "vertex "
            "lighting (better).";
        Log("***FATAL***:", msg);
#endif // #ifdef DEBUG
    }
}
