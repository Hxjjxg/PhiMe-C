// Declares the game as a game in a compiled AndroidManifest.xml: <application android:isGame="true"
// android:appCategory="game">. The original APK has neither, so the system treats it as an ordinary app.
// The two attribute names go at the end of the string pool (no existing index moves); the resource map grows to reach
// them, the strings between keep id 0 ("no resource"), which is what the platform's parser answers past its end too.
using System;
using System.IO;
using System.IO.Compression;
using System.Text;

public static class ManifestGame {
    const ushort ChunkPool = 0x0001, ChunkResMap = 0x0180, ChunkStart = 0x0102;
    const uint AttrIsGame = 0x010103F4, AttrAppCategory = 0x01010545;  // android.R.attr
    const byte TypeIntDec = 0x10, TypeBool = 0x12;

    static ushort U16(byte[] d, int p) { return BitConverter.ToUInt16(d, p); }
    static uint U32(byte[] d, int p) { return BitConverter.ToUInt32(d, p); }
    static void Put(byte[] d, int p, uint v) { BitConverter.GetBytes(v).CopyTo(d, p); }
    static void Put16(byte[] d, int p, ushort v) { BitConverter.GetBytes(v).CopyTo(d, p); }

    // the manifest of an APK, patched, written to outFile
    public static void FromApk(string apk, string outFile) {
        byte[] raw;
        using (var z = ZipFile(apk)) {
            var e = z.GetEntry("AndroidManifest.xml");
            if (e == null) throw new Exception("no AndroidManifest.xml in " + apk);
            using (var s = e.Open())
            using (var ms = new MemoryStream()) {
                s.CopyTo(ms);
                raw = ms.ToArray();
            }
        }
        File.WriteAllBytes(outFile, Patch(raw));
    }
    static ZipArchive ZipFile(string path) {
        return new ZipArchive(new FileStream(path, FileMode.Open, FileAccess.Read, FileShare.Read), ZipArchiveMode.Read);
    }

    static string PoolString(byte[] d, int pool, int index) {
        int start = pool + (int)U32(d, pool + 20);
        int at = start + (int)U32(d, pool + 28 + index * 4);
        if ((U32(d, pool + 16) & 0x100) != 0) {  // UTF-8: char count, byte count (1 or 2 bytes each)
            at += (d[at] & 0x80) != 0 ? 2 : 1;
            int n = d[at] & 0x7F;
            if ((d[at] & 0x80) != 0) { n = (n << 8) | d[at + 1]; at += 2; } else at += 1;
            return Encoding.UTF8.GetString(d, at, n);
        }
        int len = U16(d, at);
        at += 2;
        if ((len & 0x8000) != 0) { len = ((len & 0x7FFF) << 16) | U16(d, at); at += 2; }
        return Encoding.Unicode.GetString(d, at, len * 2);
    }

    static byte[] PoolEntry(string s, bool utf8) {
        var ms = new MemoryStream();
        if (utf8) {
            byte[] b = Encoding.UTF8.GetBytes(s);
            ms.WriteByte((byte)s.Length);
            ms.WriteByte((byte)b.Length);
            ms.Write(b, 0, b.Length);
            ms.WriteByte(0);
        } else {
            byte[] b = Encoding.Unicode.GetBytes(s);
            ms.Write(BitConverter.GetBytes((ushort)s.Length), 0, 2);
            ms.Write(b, 0, b.Length);
            ms.Write(new byte[2], 0, 2);
        }
        return ms.ToArray();
    }

    public static byte[] Patch(byte[] d) {
        if (d.Length < 8 || U16(d, 0) != 3) throw new Exception("not a compiled XML file");
        int pool = -1, resMap = -1, app = -1;
        for (int p = 8; p < d.Length; p += (int)U32(d, p + 4)) {
            ushort t = U16(d, p);
            if (t == ChunkPool && pool < 0) pool = p;
            else if (t == ChunkResMap && resMap < 0) resMap = p;
            else if (t == ChunkStart && app < 0 && pool >= 0 && PoolString(d, pool, (int)U32(d, p + 20)) == "application") app = p;
        }
        if (pool < 0 || resMap < 0 || app < 0) throw new Exception("manifest: string pool, resource map or <application> missing");
        if (U32(d, pool + 12) != 0) throw new Exception("manifest: styled strings are not supported");

        int nStr = (int)U32(d, pool + 8), nRes = ((int)U32(d, resMap + 4) - 8) / 4;
        if (nRes > nStr) throw new Exception("manifest: resource map longer than the string pool");
        int attrStart = app + 16 + U16(d, app + 16 + 8), attrSize = U16(d, app + 16 + 10), attrCount = U16(d, app + 16 + 12);
        if (attrSize != 20) throw new Exception("manifest: unexpected attribute size");
        uint androidNs = 0xFFFFFFFF;
        bool hasGame = false, hasCategory = false;
        for (int i = 0; i < attrCount; i++) {
            int a = attrStart + i * 20;
            uint name = U32(d, a + 4), id = name < nRes ? U32(d, resMap + 8 + (int)name * 4) : 0;
            if (id != 0 && androidNs == 0xFFFFFFFF) androidNs = U32(d, a);
            if (id == AttrIsGame) hasGame = true;
            if (id == AttrAppCategory) hasCategory = true;
        }
        if (hasGame && hasCategory) return d;  // a later game version may declare it itself
        if (androidNs == 0xFFFFFFFF) throw new Exception("manifest: android namespace not found");
        if (U16(d, app + 16 + 14) != 0 || U16(d, app + 16 + 16) != 0 || U16(d, app + 16 + 18) != 0)
            throw new Exception("manifest: <application> with id / class / style attributes is not supported");

        // string pool: two more offsets, two more strings
        bool utf8 = (U32(d, pool + 16) & 0x100) != 0;
        int poolSize = (int)U32(d, pool + 4), strStart = (int)U32(d, pool + 20), dataLen = poolSize - strStart;
        byte[] s1 = PoolEntry("isGame", utf8), s2 = PoolEntry("appCategory", utf8);
        int added = s1.Length + s2.Length, pad = (4 - (dataLen + added) % 4) % 4;
        var np = new byte[poolSize + 8 + added + pad];
        Array.Copy(d, pool, np, 0, 28 + nStr * 4);
        Put(np, 28 + nStr * 4, (uint)dataLen);
        Put(np, 28 + (nStr + 1) * 4, (uint)(dataLen + s1.Length));
        Array.Copy(d, pool + strStart, np, strStart + 8, dataLen);
        s1.CopyTo(np, strStart + 8 + dataLen);
        s2.CopyTo(np, strStart + 8 + dataLen + s1.Length);
        Put(np, 4, (uint)np.Length);
        Put(np, 8, (uint)(nStr + 2));
        Put(np, 20, (uint)(strStart + 8));

        // resource map up to the two new strings
        var nm = new byte[8 + (nStr + 2) * 4];
        Array.Copy(d, resMap, nm, 0, 8 + nRes * 4);
        Put(nm, 4, (uint)nm.Length);
        Put(nm, 8 + nStr * 4, AttrIsGame);
        Put(nm, 8 + (nStr + 1) * 4, AttrAppCategory);

        // <application>: attributes stay sorted by resource id, the ones without an id last
        int toAdd = (hasGame ? 0 : 1) + (hasCategory ? 0 : 1);
        int appSize = (int)U32(d, app + 4);
        var na = new byte[appSize + toAdd * 20];
        int attrOff = attrStart - app;
        Array.Copy(d, app, na, 0, attrOff);
        int w = attrOff, r = 0;
        Func<int, uint> idOf = i => {
            uint n = U32(d, attrStart + i * 20 + 4);
            return n < nRes ? U32(d, resMap + 8 + (int)n * 4) : 0;
        };
        Action<uint, uint, byte, uint> emit = (nameIndex, id, type, value) => {
            while (r < attrCount && idOf(r) != 0 && idOf(r) < id) {
                Array.Copy(d, attrStart + r * 20, na, w, 20);
                r++;
                w += 20;
            }
            Put(na, w, androidNs);
            Put(na, w + 4, nameIndex);
            Put(na, w + 8, 0xFFFFFFFF);
            Put16(na, w + 12, 8);
            na[w + 14] = 0;
            na[w + 15] = type;
            Put(na, w + 16, value);
            w += 20;
        };
        if (!hasGame) emit((uint)nStr, AttrIsGame, TypeBool, 0xFFFFFFFF);
        if (!hasCategory) emit((uint)nStr + 1, AttrAppCategory, TypeIntDec, 0);  // ApplicationInfo.CATEGORY_GAME
        Array.Copy(d, attrStart + r * 20, na, w, (attrCount - r) * 20);
        w += (attrCount - r) * 20;
        int tail = attrStart + attrCount * 20;
        Array.Copy(d, tail, na, w, app + appSize - tail);
        Put(na, 4, (uint)na.Length);
        Put16(na, 16 + 12, (ushort)(attrCount + toAdd));

        // the file again, chunk by chunk
        var o = new MemoryStream();
        o.Write(d, 0, 8);
        for (int p = 8; p < d.Length;) {
            int size = (int)U32(d, p + 4);
            byte[] c = p == pool ? np : p == resMap ? nm : p == app ? na : null;
            if (c != null) o.Write(c, 0, c.Length);
            else o.Write(d, p, size);
            p += size;
        }
        byte[] res = o.ToArray();
        Put(res, 4, (uint)res.Length);
        return res;
    }
}
