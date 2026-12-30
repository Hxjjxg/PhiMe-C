"""Compile the production state/geometry functions against a tiny engine/pen fixture."""
from pathlib import Path
import ctypes, subprocess, sys

source=Path(sys.argv[1]).resolve() if len(sys.argv)>1 else Path(__file__).resolve().parents[1]/'src/sketch.cpp'
root=source.parents[1]/'out/sketch-tests'
root.mkdir(parents=True,exist_ok=True)
src=source.read_text(encoding='utf-8')
def function(name):
    p=src.index(name); start=src.rfind('\n',0,p)+1
    brace=src.index('{',p); depth=1; end=brace+1
    while depth:
        depth+=(src[end]=='{')-(src[end]=='}');end+=1
    return src[start:end]+'\n'

base=r'''
typedef unsigned char uint8_t;
extern "C" int _fltused=0;
#define API extern "C" __declspec(dllexport)
#define LOG(...) ((void)0)
static double minD(double a,double b){return a<b?a:b;}
static double maxD(double a,double b){return a>b?a:b;}
static double clampD(double x,double a=0,double b=1){return minD(b,maxD(a,x));}
static double lengthD(double x,double y){return __builtin_sqrt(x*x+y*y);}
struct XY{double x,y;}; struct Quad{XY p[4];}; struct ByteColor{uint8_t r,g,b,a;};
struct Obj{bool enabled=true,alive=true,forceOff=false;float alpha=0;};
struct Handle{Obj*p=nullptr;unsigned long long h=0;void clear(){p=nullptr;h=0;}void set(Obj*o){p=o;h=1;}};
struct Hidden{Handle obj;Obj*key;int mode;bool graphic=false,enabled=false,hidden=false;};
static Hidden storage[8];static Hidden*g_hidden=storage;static int g_hiddenCount=0;
static struct{int rendererOn=1,rendererSet=1,graphicOn=1,graphicSet=1,forceOff=2,setForceOff=2;}P;
static Obj*object(const Handle&h){return h.p;}static bool alive(Obj*o){return o&&o->alive;}
template<class T>static T callm(int m,Obj*o){return (T)(m==2?o->forceOff:o->enabled);}
static bool setBool(int m,Obj*o,bool x){if(m==2)o->forceOff=x;else o->enabled=x;return true;}
static void resetSketchHud(){}
static bool failed=false;static void fail(const char*){failed=true;}
static double g_vw=1920;
static int points=0,heads=0,gold=0,maxAlpha=0;
static double minX,minY,maxX,maxY;
static void resetPen(){points=heads=gold=maxAlpha=0;minX=minY=1e30;maxX=maxY=-1e30;}
static void capture(const XY*p,int n,ByteColor c){
    for(int i=0;i<n;i++){points++;minX=minD(minX,p[i].x);minY=minD(minY,p[i].y);maxX=maxD(maxX,p[i].x);maxY=maxD(maxY,p[i].y);}
    if(c.r==232&&c.g==170)gold++;maxAlpha=(int)maxD(maxAlpha,c.a);
}
static void penPoly(const XY*p,int n,ByteColor c){capture(p,n,c);}
static void penLine(const XY*p,int n,ByteColor c,double,bool=true){capture(p,n,c);}
static void wobbled(const XY*p,int n,long,double,double,bool,ByteColor c,double){capture(p,n,c);}
struct Sample{double t;Quad q;};struct Area{int samples=0,head=0;Quad q;Sample history[80];};
static Area area;
'''
frame=src[src.index('struct Frame2 {'):src.index('static int capsule(')]
code=base+'\n'+frame+r'''
static void drawNote(const Frame2&,int,double,int,double,bool,double=1){heads++;}
'''
for name in ['static bool restore()', 'static bool keepHidden()', 'void sketchBeforeNotes()',
             'static bool nativeRendererEnabled(', 'static double perimeter(', 'static bool usableQuad(',
             'static void sampleArea(', 'static Quad sampleQuad(', 'static ByteColor rgba(', 'static void drawHold(']:
    code+=function(name)
code+=r'''
API int stateChecks(){
    Obj o;o.alpha=0;g_hiddenCount=1;Hidden&h=g_hidden[0];h.obj.set(&o);h.key=&o;h.mode=2;h.hidden=false;
    if(!keepHidden()||o.enabled||!h.enabled||!h.hidden||o.alpha!=0)return 1;
    if(!nativeRendererEnabled(&o)||!keepHidden()||!h.enabled)return 2;
    sketchBeforeNotes();if(!o.enabled||h.hidden)return 3;
    o.enabled=false;sketchBeforeNotes();if(o.enabled)return 4;
    if(!keepHidden()||h.enabled)return 5;
    sketchBeforeNotes();if(o.enabled)return 6;
    h.enabled=true;if(!restore()||o.enabled||g_hiddenCount)return 7;
    o.enabled=true;o.alpha=.3f;g_hiddenCount=1;h.obj.set(&o);h.key=&o;h.mode=2;h.hidden=false;
    keepHidden();if(o.alpha!=.3f)return 8;
    if(!restore()||!o.enabled||o.alpha!=.3f)return 9;
    return failed?10:0;
}
API int holdChecks(){
    Frame2 up{{960,800},{1,0},{0,-1}};
    resetPen();drawHold(up,0,600,false,false,3,.3,false);
    if(!points||heads||gold||maxAlpha>76||minY<197||maxY>802)return 1;
    resetPen();drawHold(up,0,600,false,true,3,1,false);if(heads||gold!=1)return 2;
    resetPen();drawHold(up,0,600,true,false,3,1,false);if(heads!=1||gold)return 3;
    Frame2 below{{960,300},{1,0},{0,1}};
    resetPen();drawHold(below,0,500,false,false,3,1,false);
    if(minY<297||maxY!=800)return 4;
    Frame2 crossing{{-10000,540},{0,-1},{1,0}};
    resetPen();drawHold(crossing,0,20000,false,false,3,1,false);
    if(!points||minX< -148||maxX>2065||minX>0||maxX<1920)return 5;
    Frame2 outside{{-10000,540},{1,0},{0,1}};
    resetPen();drawHold(outside,0,500,false,false,3,1,false);if(points)return 6;
    return 0;
}
API int areaChecks(){
    Quad square={{{0,0},{200,0},{200,200},{0,200}}};
    Quad collapsed={{{100,0},{100,0},{100,200},{100,200}}};
    if(!usableQuad(square)||usableQuad(collapsed))return 1;
    area.samples=area.head=0;area.q=square;sampleArea(area,1);
    area.q=collapsed;sampleArea(area,2);
    if(area.samples!=2||usableQuad(sampleQuad(area,2))||!usableQuad(sampleQuad(area,1)))return 2;
    return 0;
}
'''
cpp=root/'state_fixture.cpp';dll=root/'state_fixture.dll';cpp.write_text(code)
cmd=['C:/Program Files/LLVM/bin/clang++.exe','--target=x86_64-pc-windows-msvc','-O2','-shared','-nostdlib','-fno-exceptions','-fno-rtti','-fuse-ld=lld',str(cpp),'-Wl,/noentry','-o',str(dll)]
subprocess.run(cmd,check=True)
lib=ctypes.CDLL(str(dll))
for name in ['stateChecks','holdChecks','areaChecks']:
    result=getattr(lib,name)();assert result==0,(name,result)
    print('REGRESSION PASS:',name)
print('Production functions tested: renderer snapshot/restore, repeat Canvas callback, zero alpha and failed Hold alpha, rotated/below/long/offscreen Hold, collapsed area history.')
