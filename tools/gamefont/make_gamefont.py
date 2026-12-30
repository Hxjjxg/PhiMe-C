"""Font bundle for 游戏字体改为衬线体 (src/gamelang.cpp), made without the Unity editor.

The bundle is our own sketch bundle (Unity 2022.3.62f2, the game's version, per platform) with its objects replaced
by two dynamic fonts laid out exactly like the game's own imported fonts (Font + "Font Material" on the built-in
GUI/Text Shader + an empty "Font Texture"): the UI serif, and PhiMeCJK-Regular as its fallback for CJK. The game's
TapTap font file in the APK gives the Material / Texture2D / Font templates and type hashes.

  python -I make_gamefont.py <sketch bundle> <game apk> <serif ttf> <cjk otf> <out bundle>

Unity metrics of an imported font (checked on the game's Saira / DOS fonts): size 16, ascent = hhea.ascent / upm * 16,
descent = hhea.descent / upm * 16, line spacing = (ascent - descent + lineGap) / upm * 16.
"""
import copy, io, sys, zipfile, hashlib
import UnityPy
from UnityPy.enums import ClassIDType
from UnityPy.helpers.Tpk import get_typetree_node
from fontTools.ttLib import TTFont

TEMPLATE = 'assets/bin/Data/922f25809659d41b4b23147484bd150d'  # TapTap SDK font: Material 1, Texture2D 2, Font 3
SERIF_NAME = 'assets/gamefont/serif.ttf'
CJK_NAME = 'assets/gamefont/cjk.otf'


def metrics(data):
    f = TTFont(io.BytesIO(data))
    h, upm = f['hhea'], f['head'].unitsPerEm
    fam = f['name'].getDebugName(1) or 'PhiMe'
    return 16.0 * h.ascent / upm, 16.0 * h.descent / upm, 16.0 * (h.ascent - h.descent + h.lineGap) / upm, fam


def main(sketch, apk, serif, cjk, out):
    tpl = UnityPy.load(zipfile.ZipFile(apk).read(TEMPLATE)).file
    tobj = {o.path_id: o for o in tpl.objects.values()}
    tmat, ttex, tfont = (tobj[i].read_typetree() for i in (1, 2, 3))
    thash = {t.class_id: t.old_type_hash for t in tpl.types}
    shader_ext = tpl.externals[tmat['m_Shader']['m_FileID'] - 1]

    env = UnityPy.load(sketch)
    bf = env.file
    cab_old = next(k for k in bf.files if not k.endswith('.resS'))
    sf = bf.files[cab_old]
    ab_obj = next(o for o in sf.objects.values() if o.type == ClassIDType.AssetBundle)
    ab = ab_obj.read_typetree()

    # types: keep AssetBundle's (with its own tree), add Material / Texture2D / Font from the built-in trees
    base = next(t for t in sf.types if t.class_id == 142)
    types = [base]
    for cid in (21, 28, 128):
        t = copy.copy(base)
        t.class_id = cid
        t.node = get_typetree_node(cid, sf.version)
        t.old_type_hash = thash[cid]
        t.script_type_index = -1
        t.is_stripped_type = False
        t.type_dependencies = ()
        types.append(t)
    sf.types = types
    ab_obj.type_id, ab_obj.serialized_type = 0, base
    ab = ab_obj.read_typetree()  # (read with its own tree before the trees are dropped)
    # no type trees in the file (like BuildAssetBundleOptions.DisableWriteTypeTree): the game's Unity reads the
    # objects in its native layout, matched by the type hashes taken from the game's own files
    sf._enable_type_tree = False

    # externals: only the built-in resources (the shader)
    sf.externals = [shader_ext]
    shader = {'m_FileID': 1, 'm_PathID': tmat['m_Shader']['m_PathID']}

    objs = {1: ab_obj}

    def add(pid, cid, tree):
        o = copy.copy(ab_obj)
        o.path_id, o.class_id, o.type = pid, cid, ClassIDType(cid)
        o.type_id = [t.class_id for t in types].index(cid)
        o.serialized_type = types[o.type_id]
        o.data = None
        o.save_typetree(tree)
        objs[pid] = o

    def font(pid, name, data, fallback):
        asc, desc, line, fam = metrics(data)
        mat = copy.deepcopy(tmat)
        mat['m_Name'] = name + ' Material'
        mat['m_Shader'] = shader
        mat['m_SavedProperties']['m_TexEnvs'][0][1]['m_Texture'] = {'m_FileID': 0, 'm_PathID': pid + 1}
        tex = copy.deepcopy(ttex)
        tex['m_Name'] = name + ' Texture'
        f = copy.deepcopy(tfont)
        f.update(m_Name=name, m_LineSpacing=line, m_Ascent=asc, m_Descent=desc, m_FontSize=16.0, m_FontRenderingMode=0,
                 m_DefaultMaterial={'m_FileID': 0, 'm_PathID': pid - 1}, m_Texture={'m_FileID': 0, 'm_PathID': pid + 1},
                 m_FontNames=[fam], m_FontData=list(data), m_CharacterRects=[], m_KerningValues=[],
                 m_FallbackFonts=[{'m_FileID': 0, 'm_PathID': p} for p in fallback])
        add(pid - 1, 21, mat)
        add(pid, 128, f)
        add(pid + 1, 28, tex)
        print(f'  {name}: {fam}, {len(data)} bytes, ascent {asc:.3f} descent {desc:.3f} line {line:.3f}')

    sdata, cdata = open(serif, 'rb').read(), open(cjk, 'rb').read()
    font(3, 'PhiMeSerif', sdata, [6])  # material 2, font 3, texture 4
    font(6, 'PhiMeCJK', cdata, [])     # material 5, font 6, texture 7
    pp = lambda p: {'m_FileID': 0, 'm_PathID': p}
    ab['m_PreloadTable'] = [pp(p) for p in (3, 2, 4, 6, 5, 7)] + [pp(p) for p in (6, 5, 7)]
    ab['m_Container'] = [(SERIF_NAME, {'preloadIndex': 0, 'preloadSize': 6, 'asset': pp(3)}),
                         (CJK_NAME, {'preloadIndex': 6, 'preloadSize': 3, 'asset': pp(6)})]
    ab['m_MainAsset'] = {'preloadIndex': 0, 'preloadSize': 0, 'asset': pp(0)}
    ab['m_Name'] = ab['m_AssetBundleName'] = 'phimegamefont'
    ab['m_Dependencies'] = []
    ab_obj.data = None
    ab_obj.save_typetree(ab, nodes=base.node)
    sf.objects = objs

    # a CAB name of its own: Unity refuses a bundle whose files are already loaded (the sketch bundle)
    cab = 'CAB-' + hashlib.md5(b'phimegamefont' + sdata[:4096]).hexdigest()
    bf.files = {cab: sf}
    sf.name = cab
    data = bf.save(packer='lz4')
    open(out, 'wb').write(data)
    # read it back
    chk = UnityPy.load(out)
    names = sorted((o.type.name, o.read_typetree().get('m_Name')) for o in chk.objects)
    print(f'{out}: {len(data)} bytes, {names}')


if __name__ == '__main__':
    main(*sys.argv[1:6])
