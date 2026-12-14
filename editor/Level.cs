using System;
using System.IO;
using System.Drawing;
using System.Collections.Generic;

// SBL1. Both arrays run north to south, positions are in world metres (X,Z).
sealed class Level {
    public const int H=129, S=256, Limit=30;
    public byte[] Height=new byte[H*H], Ground=new byte[S*S];
    public PointF Spawn=new PointF(0,-64);
    public PointF? Camp;
    public List<PointF> Guards=new List<PointF>();

    public Level() { for(int i=0;i<Height.Length;i++) Height[i]=128; }
    public void HeightFromSurface() {
        // Each height vertex sits between four surface pixels. Average their
        // heights to soften boundaries, repeating edge pixels at the map limits.
        byte[] values={128,128,96,144}; // grass, road, water, stone
        for(int y=0;y<H;y++) for(int x=0;x<H;x++) {
            int left=Math.Max(0,2*x-1), right=Math.Min(S-1,2*x);
            int top=Math.Max(0,2*y-1)*S, bottom=Math.Min(S-1,2*y)*S;
            Height[y*H+x]=(byte)((values[Ground[top+left]]+values[Ground[top+right]]+
                                  values[Ground[bottom+left]]+values[Ground[bottom+right]])/4);
        }
    }

    public Level Copy() {
        var c=(Level)MemberwiseClone();
        c.Height=(byte[])Height.Clone();
        c.Ground=(byte[])Ground.Clone();
        c.Guards=new List<PointF>(Guards);
        return c;
    }
    public static double Distance(PointF a,PointF b) {
        double x=a.X-b.X,z=a.Y-b.Y;
        return Math.Sqrt(x*x+z*z);
    }
    static void Write(BinaryWriter w,PointF p) { w.Write(p.X); w.Write(p.Y); }
    static PointF Read(BinaryReader r,int limit) {
        var p=new PointF(r.ReadSingle(),r.ReadSingle());
        if(!(Math.Abs(p.X)<=limit && Math.Abs(p.Y)<=limit)) throw new InvalidDataException("Position outside map.");
        return p;
    }
    public void Save(string path) {
        string temp=path+"."+Guid.NewGuid()+".tmp";
        try {
            using(var w=new BinaryWriter(File.Create(temp))) {
                w.Write(0x314C4253);
                w.Write(Height); w.Write(Ground);
                Write(w,Spawn); w.Write(Camp.HasValue);
                if(Camp.HasValue) Write(w,Camp.Value);
                w.Write((byte)Guards.Count);
                foreach(var p in Guards) Write(w,p);
            }
            if(File.Exists(path)) File.Replace(temp,path,null);
            else File.Move(temp,path);
        } finally { if(File.Exists(temp)) File.Delete(temp); }
    }
    public static Level Load(string path) {
        using(var r=new BinaryReader(File.OpenRead(path))) {
            if(r.ReadInt32()!=0x314C4253) throw new InvalidDataException("Expected a Silent Breach level.");
            Level l=new Level();
            l.Height=r.ReadBytes(H*H); l.Ground=r.ReadBytes(S*S);
            if(Array.Exists(l.Ground,b=>b>3)) throw new InvalidDataException("Unknown surface.");
            l.Spawn=Read(r,116);
            int camp=r.ReadByte();
            if(camp>1) throw new InvalidDataException();
            if(camp==1) l.Camp=Read(r,84);
            int count=r.ReadByte();
            if(count>Limit) throw new InvalidDataException("Too many soldiers.");
            for(int i=0;i<count;i++) l.Guards.Add(Read(r,116));
            if(r.BaseStream.Position!=r.BaseStream.Length) throw new InvalidDataException("Unexpected trailing data.");
            return l;
        }
    }

    // Height stamps take the strongest contribution within a stroke. This
    // keeps the result independent of mouse event frequency and drag speed.
    public void Stamp(Level before,PointF p,float radius,int strength,int surface,bool raise) {
        bool relief=surface<0;
        int n=relief?H:S;
        float scale=(relief?H-1:S)/240f;
        float x=(p.X+120)*scale-(relief?0:0.5f),y=(120-p.Y)*scale-(relief?0:0.5f);
        double r=radius*scale;
        if(relief && r<1) {
            // At the smallest setting a stamp still covers one grid vertex.
            x=(float)Math.Round(x); y=(float)Math.Round(y); r=1;
        }
        for(int j=Math.Max(0,(int)(y-r));j<=Math.Min(n-1,y+r);j++)
        for(int i=Math.Max(0,(int)(x-r));i<=Math.Min(n-1,x+r);i++) {
            double d=((i-x)*(i-x)+(j-y)*(j-y))/(r*r);
            if(d>1) continue;
            int k=j*n+i;
            if(!relief) Ground[k]=(byte)surface;
            else {
                int delta=(int)Math.Round(strength*(1-d)*(1-d));
                if(d<0.5) delta=Math.Max(1,delta);
                int v=before.Height[k]+(raise?delta:-delta);
                Height[k]=(byte)(raise?Math.Min(255,Math.Max(v,Height[k])):Math.Max(0,Math.Min(v,Height[k])));
            }
        }
    }

    public static Level Example() {
        var l=new Level();
        l.Camp=new PointF(16,45);
        l.Guards.AddRange(new[]{new PointF(7,38),new PointF(27,41),new PointF(5,56),new PointF(24,49)});
        for(int y=0;y<H;y++) for(int x=0;x<H;x++) {
            double u=x/128.0,v=y/128.0;
            double f=0;
            for(int i=1;i<=16;i*=2) {
                f+=Math.Sin((u+0.07*Math.Sin(8*v))*i*10)*Math.Cos(v*i*9+0.6*i)/i;
                f+=0.45*Math.Sin((v+u)*i*13)/i;
            }
            l.Height[y*H+x]=(byte)Math.Max(0,Math.Min(255,128+59*f));
        }
        for(int y=0;y<S;y++) for(int x=0;x<S;x++) {
            double u=(x+0.5)*240/S-120,z=120-(y+0.5)*240/S;
            double river=-56+11*Math.Sin(z/19)+4*Math.Cos(z/9);
            double road=8+8*Math.Sin(z/24);
            byte type=0;
            if(l.Height[(y/2)*H+x/2]>181) type=3;
            if(Math.Abs(u-river)<10+2*Math.Sin(z/5)) type=3;
            if(Math.Abs(u-river)<6+Math.Sin(z/5)) type=2;
            if(Math.Abs(u-road)<3.6 || (u>road && Math.Abs(z+14+9*Math.Sin(u/17))<2.6)) type=1;
            l.Ground[y*S+x]=type;
        }
        return l;
    }
}
