/*
 * This file is part of ComparePlus plugin for Notepad++ (Linux port)
 * Copyright (C) 2016-2025 Pavel Nedev (pg.nedev@gmail.com)
 *
 * macOS port by Andrey Letov, 2026
 * Linux (GTK4) port by Andrew Letov, 2026
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301, USA.
 */

#include "CompareTools.h"

#include <glib.h>
#include <cstring>


// =====================================================================
//  DelayedWork — g_timeout implementation (was dispatch_after on macOS)
// =====================================================================

// The g_timeout trampoline (friend of DelayedWork so it can check the
// generation guard). DelayedWork keeps the macOS generation model:
// cancel()/re-post() bump _generation, so a stale timeout becomes a no-op.
struct DelayedWorkFire
{
    DelayedWork* self;
    uint64_t     gen;

    static gboolean fire(gpointer data)
    {
        DelayedWorkFire* ctx = (DelayedWorkFire*)data;
        DelayedWork* self = ctx->self;
        if (self->_pending && self->_generation == ctx->gen)
        {
            self->_pending = false;
            (*self)();
        }
        return G_SOURCE_REMOVE;
    }
    static void destroy(gpointer data) { delete (DelayedWorkFire*)data; }
};

bool DelayedWork::post(unsigned int delay_ms)
{
    ++_generation;
    _pending = true;

    g_timeout_add_full(G_PRIORITY_DEFAULT, delay_ms, DelayedWorkFire::fire,
                       new DelayedWorkFire{ this, _generation },
                       DelayedWorkFire::destroy);
    return true;
}


void DelayedWork::cancel()
{
    if (_pending)
    {
        ++_generation;  // invalidate any pending timeout
        _pending = false;
    }
}


// =====================================================================
//  IFStreamLineGetter (identical to the macOS implementation)
// =====================================================================

IFStreamLineGetter::IFStreamLineGetter(std::ifstream& ifs) : _ifs(ifs)
{
    if (ifs.good())
    {
        _readBuf.resize(cBuffSize);
        ifs.read(_readBuf.data(), _readBuf.size());
        _countRead = static_cast<size_t>(ifs.gcount());
    }
}


std::string IFStreamLineGetter::get()
{
    std::string lineStr;

    while (true)
    {
        const size_t pos = _readPos;

        if (lineStr.empty() || (lineStr.back() != '\r' && lineStr.back() != '\n'))
        {
            while (_readPos < _countRead &&
                    *(_readBuf.data() + _readPos) != '\r' && *(_readBuf.data() + _readPos) != '\n')
                ++_readPos;
        }

        while (_readPos < _countRead &&
                (*(_readBuf.data() + _readPos) == '\r' || *(_readBuf.data() + _readPos) == '\n'))
            ++_readPos;

        lineStr.append(_readBuf.data() + pos, _readBuf.data() + _readPos);

        if (_readPos < _countRead || !_ifs.good())
            break;

        _ifs.read(_readBuf.data(), _readBuf.size());
        _countRead = static_cast<size_t>(_ifs.gcount());
        _readPos = 0;
    }

    return lineStr;
}


// =====================================================================
//  SHA256 — GLib GChecksum (was Apple CommonCrypto)
// =====================================================================

std::vector<uint8_t> SHA256::operator()(const std::vector<char>& vec)
{
    std::vector<uint8_t> hash(32);

    GChecksum* cs = g_checksum_new(G_CHECKSUM_SHA256);
    g_checksum_update(cs, (const guchar*)vec.data(), (gssize)vec.size());
    gsize len = hash.size();
    g_checksum_get_digest(cs, hash.data(), &len);
    g_checksum_free(cs);

    return hash;
}


// =====================================================================
//  toLowerCase — UTF-8 aware via GLib (was NSString lowercaseString)
// =====================================================================

void toLowerCase(std::vector<char>& text, int /*codepage*/)
{
    if (text.empty())
        return;

    gchar* lower = g_utf8_strdown(text.data(), (gssize)text.size());
    if (!lower)
        return;

    const size_t len = strlen(lower);

    if (len == text.size())
        memcpy(text.data(), lower, len);
    else
        text.assign(lower, lower + len);   // rare: byte-length changed

    g_free(lower);
}
