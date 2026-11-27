// Tests der Zielerkennung (Schachbrettmuster, Ebenenschnitt). Ohne Qt: einfaches Programm, Rueckgabewert 0 = in Ordnung.
#include <pc/core/TargetDetect.h>
#include <pc/core/Panorama.h>
#include <cstdio>
#include <cmath>
#include <algorithm>
#include <random>

static const double kPiT = 3.14159265358979323846;
using namespace pc::core;
static int fails=0;
#define CHECK(c) do{ if(!(c)){ std::printf("FAIL %s:%d %s\n",__FILE__,__LINE__,#c); ++fails;} }while(0)

// synthetic: bright paper on gray wall, 2x2 checker, with sub-pixel center, blur and noise
static GrayImage make(int W,int H,double cx,double cy,double s,double angleDeg,double blur,double noise,unsigned seed){
    GrayImage g; g.w=W;g.h=H;g.px.resize((size_t)W*H);
    std::mt19937 rng(seed); std::normal_distribution<double> nd(0,noise);
    const double a=angleDeg*kPiT/180, ca=std::cos(a), sa=std::sin(a);
    const int SS=4;
    for(int y=0;y<H;++y)for(int x=0;x<W;++x){
        double acc=0;
        for(int sy=0;sy<SS;++sy)for(int sx=0;sx<SS;++sx){
            double px=x+(sx+0.5)/SS, py=y+(sy+0.5)/SS;
            double dx=px-cx, dy=py-cy; double u= ca*dx+sa*dy, v=-sa*dx+ca*dy;
            double val=120; // wall
            if(std::abs(u)<2.2*s && std::abs(v)<2.8*s) val=235; // paper
            if(std::abs(u)<s && std::abs(v)<s){ bool tl=(u<0)==(v<0); if(tl) val=25; }
            acc+=val;
        }
        g.px[(size_t)y*W+x]=0; double v=acc/(SS*SS);
        (void)v; g.px[(size_t)y*W+x]=(uint8_t)std::clamp(v,0.0,255.0);
    }
    // blur (box passes)
    int r=(int)std::lround(blur);
    if(r>0){ for(int pass=0;pass<2;++pass){ GrayImage t=g;
        for(int y=0;y<H;++y)for(int x=0;x<W;++x){ double sum=0;int n=0; for(int k=-r;k<=r;++k){int xx=std::clamp(x+k,0,W-1);sum+=g.px[(size_t)y*W+xx];++n;} t.px[(size_t)y*W+x]=(uint8_t)(sum/n);} g=t; t=g;
        for(int y=0;y<H;++y)for(int x=0;x<W;++x){ double sum=0;int n=0; for(int k=-r;k<=r;++k){int yy=std::clamp(y+k,0,H-1);sum+=g.px[(size_t)yy*W+x];++n;} t.px[(size_t)y*W+x]=(uint8_t)(sum/n);} g=t; } }
    for(auto&p:g.px) p=(uint8_t)std::clamp(p+nd(rng),0.0,255.0);
    return g;
}

int main(){
    // 1. subpixel accuracy at several fractional positions and scales
    for(double s: {5.0, 8.0, 14.0}){
        for(double f: {0.0,0.3,0.7}){
            const double cx=200.0+f, cy=100.0+0.5*f+0.2;
            GrayImage g=make(400,200,cx,cy,s,0,1,2.0,7);
            auto hits=detectCheckerboards(g);
            CHECK(!hits.empty());
            if(hits.empty()) continue;
            const CheckerHit&h=hits[0];
            const double err=std::hypot(h.x-cx,h.y-cy);
            std::printf("s=%.0f f=%.1f -> hit (%.3f,%.3f) true (%.3f,%.3f) err %.3f px, size %.0f score %.2f\n",s,f,h.x,h.y,cx,cy,err,h.sizePx,h.score);
            CHECK(err<0.35);
            CHECK(h.darkTopLeft);
        }
    }
    // 2. only one real target among distractors: pure wall, text-like stripes
    {
        GrayImage g=make(600,300,420.3,150.6,9,0,1,3.0,3);
        for(int y=0;y<300;++y)for(int x=0;x<150;++x) g.px[(size_t)y*600+x]=((x/6)%2)?200:60; // stripes
        auto hits=detectCheckerboards(g);
        CHECK(hits.size()>=1);
        CHECK(std::hypot(hits[0].x-420.3,hits[0].y-150.6)<0.4);
        // a second, far weaker hit must not outrank
        std::printf("distractor test: %zu hits, best (%.2f,%.2f) score %.2f\n",hits.size(),hits[0].x,hits[0].y,hits[0].score);
    }
    // 3. empty / uniform image: no hits
    { GrayImage g; g.w=300;g.h=200;g.px.assign(300*200,128); CHECK(detectCheckerboards(g).empty()); }
    // 4. polarity swapped
    { GrayImage g=make(400,200,200.4,100.4,8,0,1,2.0,5); for(auto&p:g.px)p=255-p; auto hits=detectCheckerboards(g); CHECK(!hits.empty()); if(!hits.empty()) CHECK(!hits[0].darkTopLeft); }
    // 5. wrap-around at the seam of a panorama
    { GrayImage g=make(400,200,2.5,100.4,8,0,1,2.0,5); // center near left edge: paper crosses seam
      // shift image by half so the target sits across the seam
      GrayImage w=g; for(int y=0;y<200;++y)for(int x=0;x<400;++x) w.px[(size_t)y*400+x]=g.px[(size_t)y*400+((x+3)%400)]; // moves center to x=-0.5 -> 399.5
      auto hits=detectCheckerboards(w); CHECK(!hits.empty());
      if(!hits.empty()){ double dx=std::min(std::abs(hits[0].x-399.5), 400-std::abs(hits[0].x-399.5)); std::printf("seam hit x=%.2f\n",hits[0].x); CHECK(dx<0.6);} }
    // 6. plane fit: wall plane x = 5 m (normal along x) in a small equirect depth image
    {
        const int W=2048,H=1024; std::vector<float> depth((size_t)W*H,-1.f);
        for(int y=0;y<H;++y)for(int x=0;x<W;++x){ double d[3]; panoramaDirection(x+0.5,y+0.5,W,H,d); if(d[0]>0.3){ double t=5.0/d[0]; double noise=((x*7+y*13)%11-5)*0.0004; depth[(size_t)y*W+x]=(float)(t+noise);} }
        SurfacePoint sp; bool ok=locateOnSurface(depth,W,H,W/2+0.37,H/2-0.21,6,sp);
        CHECK(ok&&sp.plane); std::printf("plane: xyz %.4f %.4f %.4f rms %.4f used %d\n",sp.xyz[0],sp.xyz[1],sp.xyz[2],sp.planeRms,sp.used);
        CHECK(std::abs(sp.xyz[0]-5.0)<0.002);
        double d[3]; panoramaDirection(W/2+0.37,H/2-0.21,W,H,d); CHECK(std::abs(sp.xyz[1]-5.0*d[1]/d[0])<0.002);
        // direction round trip
        double px,py; panoramaPixel(d,W,H,px,py); CHECK(std::abs(px-(W/2+0.37))<1e-6 && std::abs(py-(H/2-0.21))<1e-6);
        // hole in depth: fallback to nearest pixel
        std::vector<float> empty((size_t)W*H,-1.f); empty[(size_t)(H/2)*W+W/2]=4.0f;
        SurfacePoint s2; CHECK(locateOnSurface(empty,W,H,W/2+0.5,H/2+0.5,6,s2) && !s2.plane && std::abs(s2.range-4.0)<1e-6);
    }
    // 7. Rauschen / Punktraster: keine Treffer (Gleichmaessigkeit der Viertel)
    {
        std::mt19937 rng(11); GrayImage g; g.w=1024; g.h=512; g.px.resize((size_t)g.w*g.h);
        for(auto&p:g.px) p=(uint8_t)(60+rng()%140);                  // starkes Rauschen
        auto hits=detectCheckerboards(g);
        std::printf("noise: %zu hits\n",hits.size()); CHECK(hits.empty());
        for(size_t i=0;i<g.px.size();++i){ int x=i%g.w,y=i/g.w; g.px[i]=((x%3==0&&y%3==0)?220:90)+(uint8_t)(rng()%20); } // Punktraster
        hits=detectCheckerboards(g); std::printf("dot grid: %zu hits\n",hits.size()); CHECK(hits.empty());
    }
    // 8. Massstab: bei s=14 darf nicht ein winziger Massstab gemeldet werden
    { GrayImage g=make(400,200,200.3,100.4,14,0,1,2.0,9); auto hits=detectCheckerboards(g); CHECK(!hits.empty()); if(!hits.empty()) CHECK(hits[0].sizePx>=10); }
    // 9. Vergleich mit der Vorlage
    {
        GrayImage tmpl=make(500,600,250.0,220.0,60,0,1,1.0,21);       // grosse Vorlage, Feldkante 60 px
        TemplateMatcher tm(tmpl,250.0,220.0,60.0); CHECK(tm.valid());
        GrayImage img=make(300,200,150.3,100.4,10,0,1,3.0,22);        // gleiches Muster, Feldkante 10 px, mit Rauschen
        TemplateMatch good=tm.match(img,150.3,100.4,10.0);
        std::printf("template good: %.3f scale %.2f\n",good.score,good.scale); CHECK(good.score>0.85);
        TemplateMatch off=tm.match(img,150.3,100.4,13.0);              // falscher Massstab wird ueber den Faktor ausgeglichen
        std::printf("template scale-off: %.3f scale %.2f\n",off.score,off.scale); CHECK(off.score>0.8);
        // anderes Muster: Streifen
        GrayImage bad; bad.w=300; bad.h=200; bad.px.resize(300*200); for(int y=0;y<200;++y)for(int x=0;x<300;++x) bad.px[(size_t)y*300+x]=((x/10)%2)?200:60;
        TemplateMatch s1=tm.match(bad,150,100,10.0); std::printf("template stripes: %.3f\n",s1.score); CHECK(s1.score<0.5);
        // einzelnes dunkles Feld statt Schachbrett
        GrayImage one=make(300,200,150.3,100.4,10,0,1,3.0,23); for(int y=0;y<200;++y)for(int x=0;x<300;++x){ double u=x-150.3,v=y-100.4; if(u>0&&v<0&&u<10&&v>-10) one.px[(size_t)y*300+x]=25; }
        TemplateMatch s2=tm.match(one,150.3,100.4,10.0); std::printf("template single square: %.3f\n",s2.score); CHECK(s2.score<good.score-0.15);
        // Rauschen
        std::mt19937 rng(5); GrayImage nz; nz.w=300; nz.h=200; nz.px.resize(300*200); for(auto&p:nz.px) p=(uint8_t)(rng()%256);
        CHECK(tm.match(nz,150,100,10.0).score<0.5);
    }
    // 10. Ausschnitt mit Umlauf, Verkleinern, Suche im Ausschnitt
    {
        GrayImage g0=make(400,200,2.5,100.4,8,0,1,1.0,31); GrayImage g=g0; for(int y=0;y<200;++y)for(int x=0;x<400;++x) g.px[(size_t)y*400+x]=g0.px[(size_t)y*400+((x+3)%400)];   // Muster an der Naht (Mitte bei 399.5)
        GrayImage c=cropGray(g,350,50,100,100,true);                       // 380..419 -> laeuft ueber die Naht
        CheckerOptions o; o.wrapX=false; o.minSquarePx=3; o.maxSquarePx=20;
        auto hits=detectCheckerboards(c,o); std::printf("crop: %zu hits\n",hits.size()); CHECK(!hits.empty());
        if(!hits.empty()) { double fx=350+hits[0].x; std::printf("crop hit x=%.2f\n",fx); CHECK(std::abs(fx-399.5)<0.8); }
        GrayImage big=make(800,600,400.0,300.0,60,0,1,1.0,32); GrayImage sm=downscaleGray(big,4);
        CHECK(sm.w==200&&sm.h==150);
        o.minSquarePx=3; o.maxSquarePx=40; auto h2=detectCheckerboards(sm,o); CHECK(!h2.empty());
        if(!h2.empty()) { std::printf("down hit %.2f %.2f size %.1f\n",h2[0].x*4,h2[0].y*4,h2[0].sizePx*4); CHECK(std::abs(h2[0].x*4-400)<2&&std::abs(h2[0].y*4-300)<2); }
    }
    // 11. Drehung eines Panoramas: Blob bei az=0.5 rad, Drehung um z mit 1.0 rad -> erscheint bei az=-0.5
    {
        const int W=1024,H=512; std::vector<uint8_t> img((size_t)W*H,0);
        double d0[3]={std::cos(0.2)*std::cos(0.5),std::cos(0.2)*std::sin(0.5),std::sin(0.2)}; double bx,by; panoramaPixel(d0,W,H,bx,by);
        for(int y=0;y<H;++y)for(int x=0;x<W;++x){ double dd=std::hypot(x+0.5-bx,y+0.5-by); if(dd<6) img[(size_t)y*W+x]=255; }
        const double th=1.0; const double R[9]={std::cos(th),-std::sin(th),0, std::sin(th),std::cos(th),0, 0,0,1};   // Rwl: out(d) liest in(R d)
        auto out=rotateEquirect(img.data(),W,H,1,R);
        double sx=0,sy=0,sw=0; for(int y=0;y<H;++y)for(int x=0;x<W;++x){ double v=out[(size_t)y*W+x]; sx+=v*(x+0.5); sy+=v*(y+0.5); sw+=v; }
        double px=sx/sw, py=sy/sw; double d[3]; panoramaDirection(px,py,W,H,d);
        double az=std::atan2(d[1],d[0]), el=std::asin(d[2]); std::printf("rotate: az %.3f el %.3f\n",az,el);
        CHECK(std::abs(az-(-0.5))<0.02 && std::abs(el-0.2)<0.02);
        const double I[9]={1,0,0,0,1,0,0,0,1}; auto same=rotateEquirect(img.data(),W,H,1,I); int diff=0; for(size_t i=0;i<img.size();++i) if(std::abs(int(same[i])-int(img[i]))>2) ++diff; CHECK(diff<(int)(img.size()/200));
    }
    // 12. Dunkles Intensitaetsbild: gleiches Muster mit 1/6 der Helligkeit wird weiterhin gefunden (relativer Kontrast)
    {
        GrayImage g=make(400,200,200.4,100.4,10,0,1,0.6,41); for(auto&p:g.px) p=(uint8_t)(p/6);
        auto hits=detectCheckerboards(g); std::printf("dark: %zu hits\n",hits.size()); CHECK(!hits.empty());
    }
    // 13. Schraeg gesehenes Target: Drehung 15 Grad, Stauchung 0.45 (waagerecht), Scherung, Rauschen
    {
        const int W=600,H=400; GrayImage g; g.w=W; g.h=H; g.px.resize((size_t)W*H);
        std::mt19937 rng(77); std::normal_distribution<double> nd(0,2.0);
        const double cx=300.3, cy=200.6, sxp=0.45*20, syp=20, th=15*kPiT/180, k=0.15;     // Feldkante frontal 20 px
        // Abbildung Ebene(u,v in Feldkanten) -> Bild: A = Rot(th) * [[sxp,0],[k*sxp,syp]]
        const double m11=sxp, m21=k*sxp, m22=syp; const double a11=std::cos(th)*m11-std::sin(th)*m21, a12=-std::sin(th)*m22, a21=std::sin(th)*m11+std::cos(th)*m21, a22=std::cos(th)*m22;
        const double det=a11*a22-a12*a21;
        for(int y=0;y<H;++y)for(int x=0;x<W;++x){
            double acc=0; for(int sy=0;sy<3;++sy)for(int sx=0;sx<3;++sx){
                double dx=x+(sx+0.5)/3-cx, dy=y+(sy+0.5)/3-cy; double u=( a22*dx-a12*dy)/det, v=(-a21*dx+a11*dy)/det;
                double val=120; if(std::abs(u)<2.2&&std::abs(v)<2.8) val=235; if(std::abs(u)<1&&std::abs(v)<1&&((u<0)==(v<0))) val=25; acc+=val; }
            g.px[(size_t)y*W+x]=(uint8_t)std::clamp(acc/9+nd(rng),0.0,255.0); }
        auto js=detectJunctions(g,100);
        double best=1e9; for(auto&j:js) best=std::min(best,std::hypot(j.x-cx,j.y-cy));
        std::printf("oblique: %zu junctions, nearest %.2f px\n",js.size(),best); CHECK(best<2.0);
        GrayImage tmpl=make(500,600,250.0,220.0,60,0,1,1.0,21);
        AffineMatcher am(tmpl,250.0,220.0,60.0); CHECK(am.valid());
        auto m=am.match(g,cx+1.5,cy-1.0,20.0,false);
        std::printf("oblique match: ncc %.3f size %.2f (true %.2f) centre err %.2f px\n",m.score,m.sizePx(),std::sqrt(std::abs(det)),std::hypot(m.cx-cx,m.cy-cy));
        CHECK(m.score>0.9); CHECK(std::hypot(m.cx-cx,m.cy-cy)<0.7);
        { double rx=m.cx, ry=m.cy; bool ok=refineSaddle(g,m.sizePx(),rx,ry); std::printf("oblique refineSaddle: ok %d err %.3f px\n",ok,std::hypot(rx-cx,ry-cy)); }
        // kein Muster: Streifen schraeg
        GrayImage bad=g; for(int y=0;y<H;++y)for(int x=0;x<W;++x) bad.px[(size_t)y*W+x]=(uint8_t)(((x+y/2)/6)%2?200:60);
        CHECK(am.match(bad,cx,cy,20.0,false).score<0.7);
        // Aufbau der vier Felder: echtes Muster besteht, Streifen und Rauschen nicht
        QuadCheck qg=checkQuadrants(g,m,false);
        std::printf("quad: contrast %.0f michelson %.2f diag %.2f spread %.2f ok %d\n",qg.contrast,qg.michelson,qg.diagonal,qg.spread,qg.ok);
        CHECK(qg.ok);
        CHECK(!checkQuadrants(bad,m,false).ok);
        GrayImage noise=g; std::mt19937 r2(5); for(auto&p:noise.px) p=(uint8_t)(r2()%256);
        CHECK(!checkQuadrants(noise,m,false).ok);
    }
    std::printf(fails?"FEHLER\n":"alle Tests bestanden\n");
    return fails?1:0;
}
