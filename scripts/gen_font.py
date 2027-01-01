"""Generate core/src/font.blood from stroke glyphs. Needs shapely: python3 scripts/gen_font.py"""
from pathlib import Path
from shapely.geometry import LineString, Polygon
from shapely.ops import unary_union
G={ 'A':["0,0 2,6 4,0","0.8,2.2 3.2,2.2"],'B':["0,0 0,6 2.6,6 3.6,5.4 3.6,3.8 2.6,3.2 0,3.2","2.6,3.2 4,2.6 4,0.7 2.8,0 0,0"],
'C':["4,1 3,0 1,0 0,1 0,5 1,6 3,6 4,5"],'D':["0,0 0,6 2.5,6 4,4.6 4,1.4 2.5,0 0,0"],'E':["4,0 0,0 0,6 4,6","0,3.1 3.2,3.1"],
'F':["0,0 0,6 4,6","0,3.1 3.2,3.1"],'G':["4,5 3,6 1,6 0,5 0,1 1,0 3,0 4,1 4,2.8 2.4,2.8"],'H':["0,0 0,6","4,0 4,6","0,3 4,3"],
'I':["0.8,0 3.2,0","0.8,6 3.2,6","2,0 2,6"],'J':["4,6 4,1 3,0 1,0 0,1 0,1.8"],'K':["0,0 0,6","4,6 0,2.6","1.3,3.7 4,0"],'L':["0,6 0,0 4,0"],
'M':["0,0 0,6 2,3 4,6 4,0"],'N':["0,0 0,6 4,0 4,6"],'O':["1,0 3,0 4,1 4,5 3,6 1,6 0,5 0,1 1,0"],'P':["0,0 0,6 3,6 4,5.2 4,3.6 3,2.8 0,2.8"],
'Q':["1,0 3,0 4,1 4,5 3,6 1,6 0,5 0,1 1,0","2.4,1.8 4.2,-0.4"],'R':["0,0 0,6 3,6 4,5.2 4,3.8 3,3 0,3","2,3 4,0"],
'S':["4,5 3,6 1,6 0,5 0,4 1,3.2 3,2.8 4,2 4,1 3,0 1,0 0,1"],'T':["0,6 4,6","2,6 2,0"],'U':["0,6 0,1 1,0 3,0 4,1 4,6"],'V':["0,6 2,0 4,6"],
'W':["0,6 1,0 2,3.6 3,0 4,6"],'X':["0,0 4,6","0,6 4,0"],'Y':["0,6 2,3 4,6","2,3 2,0"],'Z':["0,6 4,6 0,0 4,0"],
'0':["1,0 3,0 4,1 4,5 3,6 1,6 0,5 0,1 1,0","1.2,1.6 2.8,4.4"],'1':["0.6,4.8 2,6 2,0","0.6,0 3.4,0"],'2':["0,5 1,6 3,6 4,5 4,3.9 0,0 4,0"],
'3':["0,5.2 1,6 3,6 4,5.2 4,4 3,3.2 1.6,3.2","3,3.2 4,2.4 4,0.9 3,0 1,0 0,0.8"],'4':["3,0 3,6 0,1.8 4.2,1.8"],'5':["4,6 0.4,6 0.2,3.4 2.8,3.6 4,2.6 4,1 3,0 1,0 0,0.8"],
'6':["3.8,5.4 3,6 1,6 0,5 0,1 1,0 3,0 4,1 4,2.4 3,3.4 1,3.4 0,2.6"],'7':["0,6 4,6 1.4,0"],'8':["1,3.2 0,4 0,5.2 1,6 3,6 4,5.2 4,4 3,3.2 1,3.2 0,2.3 0,0.9 1,0 3,0 4,0.9 4,2.3 3,3.2"],
'9':["0.2,0.6 1,0 3,0 4,1 4,5 3,6 1,6 0,5 0,3.6 1,2.6 3,2.6 4,3.4"],'-':["0.6,3 3.4,3"],'+':["0.4,3 3.6,3","2,1.4 2,4.6"],'.':["1.9,0 2.1,0"],',':["2.1,0.1 1.6,-1"],
':':["1.9,1 2.1,1","1.9,4 2.1,4"],'/':["0,0 4,6"],'!':["2,6 2,2","1.9,0 2.1,0"],'?':["0,5 1,6 3,6 4,5 4,4 2,2.8 2,2","1.9,0 2.1,0"],'=':["0.4,2 3.6,2","0.4,4 3.6,4"],
'(':["3,6.4 1.6,4.6 1.6,1.4 3,-0.4"],')':["1,6.4 2.4,4.6 2.4,1.4 1,-0.4"],'_':["0,-0.6 4,-0.6"],"#":["1.2,0 1.6,6","2.6,0 3,6","0,2 4,2","0,4 4,4"],"%":["0,0 4,6","0.5,5 1.3,5","2.7,1 3.5,1"],"&":["4,0 0.8,4.4 0.8,5.4 1.6,6 2.6,6 3.2,5.2 2.8,4.2 0,2 0,0.8 1,0 2.4,0 4,2"],"'":["2,6 2,4.8"]}
out=[]
for ch,ss in G.items():
    u=unary_union([LineString([tuple(map(float,p.split(','))) for p in s.split()]).buffer(0.42,cap_style=3,join_style=1,quad_segs=2) for s in ss]).simplify(0.012)
    polys=[u] if u.geom_type=='Polygon' else list(u.geoms)
    loops=[]
    for p in polys:
        assert p.is_valid
        def fmt(r,ccw):
            c=list(r.coords)[:-1]
            a=sum(c[i][0]*c[(i+1)%len(c)][1]-c[(i+1)%len(c)][0]*c[i][1] for i in range(len(c)))
            if (a>0)!=ccw: c=c[::-1]
            return ' '.join(f"{round(x*100)} {round(y*100)}" for x,y in c)
        loops.append(fmt(p.exterior,True)); loops+= [fmt(h,False) for h in p.interiors]
    out.append(ch+'|'.join(loops))
s=';'.join(out)
assert '"' not in s and '\\' not in s
# ';' separates glyphs, so ';' itself is not a glyph
parts=[s[i:i+200] for i in range(0,len(s),200)]
src='''namespace sculta_core

// Built-in uppercase stroke font: glyphs split by ';', each a character then
// its outline loops split by '|', as x y pairs in hundredths of a grid cell
// (capitals are 6 cells tall). Outer loops are counter-clockwise.
const FONT: str = "'''+s+'''"

pub fn text_sketch(text: str, height: f64) -> Sketch fails { Bad } {
    let out = Sketch { loops: [] }
    let glyphs = FONT.split(";")
    let k = height / 684.0
    let pen: f64 = 0.0
    let any = false
    for i in 0..text.len() {
        let ch = text.byte(i)
        let up = if ch >= 97u8 && ch <= 122u8 { ch - 32u8 } else { ch }
        if up == 32u8 { pen = pen + 400.0; continue }
        let hit = false
        for g in glyphs {
            if g.byte(0) != up { continue }
            hit = true
            any = true
            for l in g[1..g.len()].clone().split("|") {
                let nums: Vec<f64> = []
                for t in l.split(" ") { nums.push(std.num.parse_f64(t) catch { std.Malformed { .. } => 0.0 }) }
                let pts: Vec<Vec2> = []
                for q in 0..nums.len() / 2 { pts.push(v2((nums[q * 2] + pen) * k, (nums[q * 2 + 1] + 42.0) * k)) }
                out.loops.push(pts)
            }
        }
        if !hit { fail Bad { msg: "the built-in font has no glyph at position ${i + 1} of \\"${text}\\"" } }
        pen = pen + 580.0
    }
    if !any { fail Bad { msg: "text is empty" } }
    // Centre horizontally on the origin.
    let mid = (pen - 580.0 + 400.0) * k / 2.0
    out.translate(v2(-mid, 0.0))
}

test "every glyph extrudes to a closed solid" {
    provide { std.tasks.PoolTasks } {
    let all = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-+.,:/!?=()_#%&'"
    for i in 0..all.len() {
        let m = extrude_mesh(text_sketch(all[i..i + 1].clone(), 1.0)?, 0.0, 0.2)?
        assert is_closed_oriented(m) && m.volume() > 0.0
    }
    }
}
'''
(Path(__file__).resolve().parent.parent / 'core/src/font.blood').write_text(src)
print(len(s))
