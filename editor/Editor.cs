using System;
using System.IO;
using System.Linq;
using System.Drawing;
using System.Drawing.Imaging;
using System.Drawing.Drawing2D;
using System.Windows.Forms;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;

sealed class Editor : Form {
    static Color C(int rgb) { return Color.FromArgb(unchecked((int)0xff000000)|rgb); }
    static readonly Color bg=C(0x10161a), panel=C(0x192329), line=C(0x34434a), ink=C(0xe4eeed),
        pale=C(0x9caeb4), mint=C(0x8fe7c2), red=C(0xff796b), gold=C(0xffce70);
    static readonly Color[] paints={C(0x568b50),C(0x92603e),C(0x3385b5),C(0x919598)};
    static readonly string[] surfaces={"Grass","Road","Water","Stone"};
    static readonly string[] tools={"Floor","Soldier","Player spawn","Compound","Erase"};
    readonly Font regular=new Font("Segoe UI",10), bold=new Font("Segoe UI",10,FontStyle.Bold),
        small=new Font("Segoe UI",9), title=new Font("Segoe UI",14,FontStyle.Bold);
    readonly List<Tuple<Rectangle,Action>> buttons=new List<Tuple<Rectangle,Action>>();
    readonly List<Level> undo=new List<Level>(),redo=new List<Level>();
    Level map=Level.Example(), saved, before;
    string file, status="";
    int tool=0,paint=0,radius=10,strength=24,slider=-1,side=-1;
    bool raise=true, reversed, dirtyImages=true;
    Point cursor=new Point(-1,-1);
    PointF previous;
    Rectangle left,right;
    Rectangle[] sliders=new Rectangle[2];
    Bitmap heights,ground;
    const string Filter="Silent Breach level (*.sbl)|*.sbl";
    public Editor() {
        Text="Silent Breach   /   Level editor";
        DoubleBuffered=true; KeyPreview=true; BackColor=bg;
        AutoScaleMode=AutoScaleMode.None;
        MinimumSize=new Size(1020,680);
        ClientSize=new Size(1280,848);
        StartPosition=FormStartPosition.CenterScreen;
        if(Screen.PrimaryScreen.WorkingArea.Height<910) WindowState=FormWindowState.Maximized;
        ResizeRedraw=true;
        saved=map;
        FormClosing+=(s,e)=>e.Cancel=!MayDiscard();
    }
    protected override void Dispose(bool disposing) {
        if(disposing) {
            if(heights!=null) heights.Dispose();
            if(ground!=null) ground.Dispose();
            regular.Dispose(); bold.Dispose(); small.Dispose(); title.Dispose();
        }
        base.Dispose(disposing);
    }
    static Bitmap Pixels(byte[] data,int n,bool gray) {
        var b=new Bitmap(n,n,PixelFormat.Format32bppArgb);
        var bits=b.LockBits(new Rectangle(0,0,n,n),ImageLockMode.WriteOnly,b.PixelFormat);
        int[] pixels=new int[data.Length];
        for(int i=0;i<data.Length;i++)
            pixels[i]=gray?unchecked((int)0xff000000)|data[i]*65793:paints[data[i]].ToArgb();
        Marshal.Copy(pixels,0,bits.Scan0,pixels.Length);
        b.UnlockBits(bits);
        return b;
    }
    static void Fill(Graphics g,Color c,Rectangle r) { using(var b=new SolidBrush(c)) g.FillRectangle(b,r); }
    static void Label(Graphics g,string s,Font f,Color c,int x,int y,int w,int h,bool center=false) {
        TextRenderer.DrawText(g,s,f,new Rectangle(x,y,w,h),c,TextFormatFlags.NoPrefix|TextFormatFlags.EndEllipsis|
            TextFormatFlags.SingleLine|TextFormatFlags.VerticalCenter|(center?TextFormatFlags.HorizontalCenter:TextFormatFlags.Left));
    }
    void Button(Graphics g,int x,int y,int w,string s,Action click,bool active=false,Color? dot=null) {
        Rectangle r=new Rectangle(x,y,w,34);
        Fill(g,active?mint:r.Contains(cursor)?line:C(0x253139),r);
        if(dot.HasValue) {
            using(var b=new SolidBrush(dot.Value)) g.FillEllipse(b,x+10,y+11,12,12);
            Label(g,s,bold,active?bg:ink,x+26,y,w-27,34);
        } else Label(g,s,bold,active?bg:ink,x,y,w,34,true);
        buttons.Add(Tuple.Create(r,click));
    }
    void Slider(Graphics g,int i,int x,int y,int w,string name,int val,int max,string suffix) {
        Label(g,name+"  "+val+suffix,bold,ink,x,y,126,34);
        Rectangle r=new Rectangle(x+128,y,w-140,34);
        sliders[i]=r;
        int pos=r.X+(int)(r.Width*(val-1f)/(max-1));
        Fill(g,line,new Rectangle(r.X,r.Y+15,r.Width,4));
        Fill(g,mint,new Rectangle(r.X,r.Y+15,pos-r.X,4));
        using(var b=new SolidBrush(mint)) g.FillEllipse(b,pos-7,y+10,14,14);
    }
    static PointF World(Rectangle r,Point p) {
        return new PointF((p.X-r.Left)*240f/r.Width-120,120-(p.Y-r.Top)*240f/r.Height);
    }
    static PointF ScreenPoint(Rectangle r,PointF p) {
        return new PointF(r.Left+(p.X+120)*r.Width/240,r.Top+(120-p.Y)*r.Height/240);
    }
    void Marker(Graphics g,PointF world,bool player) {
        var p=ScreenPoint(right,world);
        using(var outline=new Pen(bg,3))
        using(var b=new SolidBrush(player?mint:red)) {
            if(player) {
                var pts=new[]{new PointF(p.X,p.Y-11),new PointF(p.X+9,p.Y+8),
                    new PointF(p.X,p.Y+4),new PointF(p.X-9,p.Y+8)};
                g.FillPolygon(b,pts); g.DrawPolygon(outline,pts);
            } else {
                g.FillEllipse(b,p.X-6,p.Y-6,12,12); g.DrawEllipse(outline,p.X-6,p.Y-6,12,12);
            }
        }
    }
    void Compound(Graphics g,PointF world,bool ghost) {
        var p=ScreenPoint(right,world);
        float m=right.Width/240f;
        using(var edge=new Pen(gold,2))
        using(var b=new SolidBrush(Color.FromArgb(ghost?65:155,bg))) {
            if(ghost) edge.DashStyle=DashStyle.Dash;
            g.FillRectangle(b,p.X-20*m,p.Y-20*m,40*m,40*m);
            g.DrawRectangle(edge,p.X-20*m,p.Y-20*m,40*m,40*m);
            g.DrawRectangle(edge,p.X,p.Y-13*m,16*m,14*m);
            g.DrawLine(edge,p.X-3*m,p.Y+18*m,p.X+3*m,p.Y+18*m);
        }
    }
    protected override void OnPaint(PaintEventArgs e) {
        Graphics g=e.Graphics;
        g.Clear(bg); buttons.Clear();
        int w=ClientSize.Width,h=ClientSize.Height;
        int n=Math.Min((w-68)/2,h-245),margin=(w-2*n-20)/2;
        left=new Rectangle(margin,188,n,n); right=new Rectangle(margin+n+20,188,n,n);
        Fill(g,panel,new Rectangle(0,0,w,64));
        Label(g,"Level editor",title,mint,20,0,158,64);
        Label(g,(map==saved?"":"* ")+(file==null?"Untitled":Path.GetFileName(file)),regular,pale,180,0,w-710,64);
        Button(g,w-516,15,66,"New",NewMap);
        Button(g,w-443,15,66,"Load",LoadMap);
        Button(g,w-370,15,66,"Save",()=>SaveMap(false));
        Button(g,w-297,15,80,"Save as",()=>SaveMap(true));
        Button(g,w-210,15,54,"Undo",()=>History(undo,redo));
        Button(g,w-149,15,54,"Redo",()=>History(redo,undo));
        Button(g,w-88,15,68,"Play",Play,true);

        int half=w/2;
        Label(g,"01    HEIGHT",bold,pale,20,74,105,34);
        Button(g,126,74,96,"+  Lighten",()=>raise=true,raise);
        Button(g,228,74,96,"-  Darken",()=>raise=false,!raise);
        Button(g,330,74,160,"Height from surface",HeightFromSurface);
        Slider(g,0,20,118,half-44,"Strength",strength,100,"%");
        Label(g,"02    SURFACE",bold,pale,half+10,74,122,34);
        int cell=Math.Min(106,(half-142)/4);
        for(int i=0;i<4;i++) {
            int k=i;
            Button(g,half+130+cell*i,74,cell-5,surfaces[i],()=>{ paint=k;tool=0; },tool==0 && paint==k,paints[i]);
        }
        Slider(g,1,half+10,118,half-30,"Radius",radius,36," m");
        Label(g,"Low     -12 m",small,pale,left.Left,154,n/2,30);
        Label(g,"High     +12 m",small,pale,left.Right-93,154,93,30);
        Label(g,"240 x 240 m    /    North up",small,pale,right.Left,154,n-150,30);
        Label(g,"Soldiers   "+map.Guards.Count+" / "+Level.Limit,small,pale,right.Right-130,154,130,30);
        if(dirtyImages) {
            if(heights!=null) heights.Dispose();
            if(ground!=null) ground.Dispose();
            heights=Pixels(map.Height,Level.H,true);
            ground=Pixels(map.Ground,Level.S,false); dirtyImages=false;
        }
        g.InterpolationMode=InterpolationMode.Bilinear;
        g.PixelOffsetMode=PixelOffsetMode.Half;
        g.DrawImage(heights,left,0.5f,0.5f,128,128,GraphicsUnit.Pixel);
        g.InterpolationMode=InterpolationMode.NearestNeighbor;
        g.DrawImage(ground,right);
        g.SmoothingMode=SmoothingMode.AntiAlias;
        if(map.Camp.HasValue) Compound(g,map.Camp.Value,false);
        foreach(var p in map.Guards) Marker(g,p,false);
        Marker(g,map.Spawn,true);
        bool inLeft=left.Contains(cursor),inRight=right.Contains(cursor);
        string info="Right-click to reverse or erase. Scroll to resize. Ctrl+Z to undo.";
        if(inLeft || inRight) {
            Rectangle r=inLeft?left:right;
            var p=World(r,cursor);
            info=String.Format("X {0,5:F1}    Z {1,5:F1}    /    {2}",p.X,p.Y,
                inLeft?(raise?"Lighten":"Darken"):tool==0?surfaces[paint]:tools[tool]);
            g.SetClip(r);
            if(inRight && tool==3) Compound(g,Bound(p,84),true);
            else {
                float rad=inRight && (tool==1||tool==2)?8:radius*n/240f;
                using(var dark=new Pen(bg,3)) g.DrawEllipse(dark,cursor.X-rad,cursor.Y-rad,2*rad,2*rad);
                g.DrawEllipse(Pens.White,cursor.X-rad,cursor.Y-rad,2*rad,2*rad);
            }
            g.ResetClip();
        }
        int row=right.Bottom+10;
        Label(g,"INSTANCES",bold,pale,18,row,109,34);
        int[] widths={70,96,134,124,71};
        Color?[] dots={null,red,mint,gold,null};
        for(int i=0,x=127;i<tools.Length;x+=widths[i++]+6) {
            int k=i;
            Button(g,x,row,widths[i],tools[i],()=>tool=k,tool==i,dots[i]);
        }
        Label(g,status.Length>0?status:info,small,status.Length>0?gold:pale,662,row,w-675,34);
    }
    static PointF Bound(PointF p,int limit) {
        return new PointF(Math.Max(-limit,Math.Min(limit,p.X)),Math.Max(-limit,Math.Min(limit,p.Y)));
    }
    void BeginStroke(int pane,PointF p,bool reverse) {
        before=map; map=map.Copy(); side=pane; reversed=reverse;
        previous=p; Stamp(p,true);
    }
    void Stamp(PointF p,bool first) {
        if(side==0 || tool==0) {
            map.Stamp(before,p,radius,strength,side==0?-1:reversed?0:paint,raise!=reversed);
            dirtyImages=true;
        } else if(reversed || tool==4) {
            float reach=Math.Max(radius,4);
            map.Guards.RemoveAll(pt=>Level.Distance(p,pt)<=reach);
            if(map.Camp.HasValue && Level.Distance(map.Camp.Value,p)<=reach) map.Camp=null;
        } else if(tool==1) {
            p=Bound(p,116);
            if(map.Guards.Count>=Level.Limit) status="Soldier limit reached";
            else if(!map.Guards.Any(pt=>Level.Distance(p,pt)<(first?2:5.9))) map.Guards.Add(p);
        } else if(tool==2) map.Spawn=Bound(p,116);
        else if(tool==3) map.Camp=Bound(p,84);
    }
    void StrokeTo(PointF p) {
        double length=Level.Distance(previous,p);
        double spacing=side==1 && tool==1 && !reversed?6:Math.Max(0.35,radius*0.22);
        if(side==1 && tool==1 && !reversed) {
            if(length<spacing) return;
            while(length>=spacing) {
                previous=new PointF(previous.X+(float)((p.X-previous.X)*spacing/length),
                                    previous.Y+(float)((p.Y-previous.Y)*spacing/length));
                Stamp(previous,false);
                length=Level.Distance(previous,p);
            }
            return;
        }
        int count=Math.Max(1,(int)Math.Ceiling(length/spacing));
        for(int i=1;i<=count;i++) Stamp(new PointF(previous.X+(p.X-previous.X)*i/count,
            previous.Y+(p.Y-previous.Y)*i/count),false);
        previous=p;
    }
    void HeightFromSurface() {
        var next=map.Copy();
        next.HeightFromSurface();
        if(map.Height.SequenceEqual(next.Height)) {
            status="Height already matches the surface.";
            return;
        }
        Remember(map);
        map=next;
        dirtyImages=true;
        status="Height initialized from surface. Ctrl+Z to undo.";
    }
    void Remember(Level previousMap) {
        undo.Add(previousMap);
        redo.Clear();
        if(undo.Count>60) undo.RemoveAt(0);
    }
    void EndStroke() {
        if(before!=null) {
            Remember(before);
            before=null;
        }
        slider=side=-1; Capture=false;
    }
    void Adjust(int x) {
        var r=sliders[slider];
        double f=Math.Min(1,Math.Max(0,(x-r.Left)/(double)r.Width));
        if(slider==0) strength=1+(int)Math.Round(f*99);
        else radius=1+(int)Math.Round(f*35);
    }
    protected override void OnMouseDown(MouseEventArgs e) {
        if(side>=0 || slider>=0 || (e.Button!=MouseButtons.Left && e.Button!=MouseButtons.Right)) return;
        cursor=e.Location; status="";
        if(left.Contains(cursor)||right.Contains(cursor)) {
            int pane=left.Contains(cursor)?0:1;
            BeginStroke(pane,World(pane==0?left:right,cursor),e.Button==MouseButtons.Right);
            Capture=true;
        } else if(e.Button==MouseButtons.Left) {
            for(int i=0;i<2;i++) if(sliders[i].Contains(cursor)) {
                slider=i; Adjust(cursor.X); Capture=true;
            }
            var b=buttons.Find(item=>item.Item1.Contains(cursor));
            if(b!=null) b.Item2();
        }
        Invalidate();
    }
    protected override void OnMouseMove(MouseEventArgs e) {
        cursor=e.Location;
        if(side<0 && (left.Contains(cursor) || right.Contains(cursor))) status="";
        if(slider>=0) Adjust(cursor.X);
        else if(side>=0) {
            Rectangle r=side==0?left:right;
            StrokeTo(Bound(World(r,cursor),120));
        }
        Invalidate();
    }
    protected override void OnMouseUp(MouseEventArgs e) { EndStroke(); Invalidate(); }
    protected override void OnMouseCaptureChanged(EventArgs e) {
        if(!Capture && (side>=0 || slider>=0)) EndStroke();
        base.OnMouseCaptureChanged(e);
    }
    protected override void OnMouseWheel(MouseEventArgs e) {
        radius=Math.Max(1,Math.Min(36,radius+Math.Sign(e.Delta))); Invalidate();
    }
    protected override void OnMouseLeave(EventArgs e) { cursor=new Point(-1,-1); Invalidate(); }
    protected override void OnKeyDown(KeyEventArgs e) {
        if(!e.Control || Capture) return;
        switch(e.KeyCode) {
            case Keys.Z: History(undo,redo); break;
            case Keys.Y: History(redo,undo); break;
            case Keys.S: SaveMap(e.Shift); break;
            case Keys.O: LoadMap(); break;
            case Keys.N: NewMap(); break;
        }
        Invalidate();
    }
    void History(List<Level> from,List<Level> to) {
        if(from.Count==0) return;
        to.Add(map); map=from[from.Count-1]; from.RemoveAt(from.Count-1);
        dirtyImages=true; status="";
    }
    bool MayDiscard() {
        if(map==saved) return true;
        var answer=MessageBox.Show(this,"Save your changes first?",Text,MessageBoxButtons.YesNoCancel);
        return answer==DialogResult.No || (answer==DialogResult.Yes && SaveMap(false));
    }
    void Reset(Level l,string path) {
        map=saved=l; file=path; undo.Clear(); redo.Clear(); dirtyImages=true;
        tool=paint=0; status=""; Invalidate();
    }
    void NewMap() { if(MayDiscard()) Reset(new Level(),null); }
    void LoadMap() {
        if(!MayDiscard()) return;
        using(var d=new OpenFileDialog{Filter=Filter,RestoreDirectory=true}) {
            if(d.ShowDialog(this)!=DialogResult.OK) return;
            try { Reset(Level.Load(d.FileName),d.FileName); }
            catch(Exception ex) { MessageBox.Show(this,ex.Message,"Could not load level"); }
        }
    }
    bool SaveMap(bool choose) {
        string path=file;
        if(choose || path==null) using(var d=new SaveFileDialog{Filter=Filter,DefaultExt="sbl",RestoreDirectory=true}) {
            if(d.ShowDialog(this)!=DialogResult.OK) return false;
            path=d.FileName;
        }
        try {
            map.Save(path); file=path; saved=map; status="Saved "+Path.GetFileName(file);
            return true;
        } catch(Exception ex) { MessageBox.Show(this,ex.Message,"Could not save level"); return false; }
    }
    void Play() {
        string path=Path.Combine(Path.GetTempPath(),"Breach-"+Guid.NewGuid()+".sbl");
        try {
            map.Save(path);
            string dir=AppDomain.CurrentDomain.BaseDirectory;
            var child=new Process();
            child.StartInfo=new ProcessStartInfo(Path.Combine(dir,"DirectXFPS.exe"),"--windowed --level \""+path+"\""){WorkingDirectory=dir};
            child.EnableRaisingEvents=true;
            child.Exited+=(s,e)=>{ try { File.Delete(path); } catch(IOException) {} child.Dispose(); };
            child.Start();
        } catch(Exception ex) { MessageBox.Show(this,ex.Message,"Could not start game"); }
    }

    [DllImport("user32.dll")]
    static extern IntPtr SendMessage(IntPtr hwnd,int message,IntPtr keys,IntPtr coords);
    void Drag(Point start,Point end) {
        SendMessage(Handle,0x201,(IntPtr)1,(IntPtr)(start.X | (start.Y<<16)));
        SendMessage(Handle,0x200,(IntPtr)1,(IntPtr)(end.X | (end.Y<<16)));
        SendMessage(Handle,0x202,IntPtr.Zero,(IntPtr)(end.X | (end.Y<<16)));
    }
    void Test(string dir) {
        Directory.CreateDirectory(dir);
        WindowState=FormWindowState.Normal; ClientSize=new Size(1280,848);
        using(var b=new Bitmap(Width,Height)) {
            DrawToBitmap(b,new Rectangle(0,0,Width,Height));
            b.Save(Path.Combine(dir,"editor.png"),ImageFormat.Png);
        }
        map.Save(Path.Combine(dir,"example.sbl"));
        var original=map;
        var generate=new Point(410,90);
        Drag(generate,generate);
        if(map==original || !map.Ground.SequenceEqual(original.Ground) ||
           map.Spawn!=original.Spawn || map.Camp!=original.Camp || !map.Guards.SequenceEqual(original.Guards))
            throw new Exception("Surface conversion changed placements or paint");
        map.Save(Path.Combine(dir,"generated.sbl"));
        using(var b=new Bitmap(Width,Height)) {
            DrawToBitmap(b,new Rectangle(0,0,Width,Height));
            b.Save(Path.Combine(dir,"generated.png"),ImageFormat.Png);
        }
        var generated=map;
        Drag(generate,generate);
        History(undo,redo);
        if(map!=original) throw new Exception("Height undo");
        History(redo,undo);
        if(map!=generated) throw new Exception("Height redo");
        var sample=new Level();
        for(int i=0;i<Level.S*Level.S;i++)
            sample.Ground[i]=(byte)((i%Level.S)/128+2*((i/Level.S)/128));
        sample.HeightFromSurface();
        if(sample.Height[0]!=128 || sample.Height[128]!=128 || sample.Height[128*129]!=96 ||
           sample.Height[129*129-1]!=144 || sample.Height[64*129+64]!=124)
            throw new Exception("Height mapping or edge alignment");
        Reset(new Level(),null);
        PointF p=new PointF(0,0);
        int mid=Level.H*64+64;
        var center=new Point(left.Left+left.Width/2,left.Top+left.Height/2);
        Drag(center,new Point(center.X+60,center.Y));
        if(map.Height[mid]<=128 || map.Height[mid+10]<=128) throw new Exception("Mouse brush");
        Drag(new Point(sliders[0].Left+5,130),new Point(sliders[0].Right-1,130));
        if(strength<99) throw new Exception("Slider drag");
        var water=new Point(ClientSize.Width/2+130+2*Math.Min(106,(ClientSize.Width/2-142)/4)+32,89);
        Drag(water,water);
        var tile=new Point(right.Left+right.Width/2,right.Top+right.Height/2);
        Drag(tile,tile);
        if(map.Ground[128*256+128]!=2) throw new Exception("Water tool");
        strength=24;
        Reset(new Level(),null);
        BeginStroke(0,p,false); StrokeTo(new PointF(30,0)); EndStroke();
        if(map.Height[mid]!=152 || map.Height[mid+16]!=152) throw new Exception("Lighten");
        BeginStroke(0,p,true); EndStroke();
        if(map.Height[mid]!=128) throw new Exception("Darken");
        History(undo,redo); if(map.Height[mid]!=152) throw new Exception("Undo");
        History(redo,undo); if(map.Height[mid]!=128) throw new Exception("Redo");
        for(paint=1;paint<=3;paint++) {
            BeginStroke(1,new PointF(-20*paint,0),false); EndStroke();
        }
        tool=2; BeginStroke(1,new PointF(-5,-41),false); EndStroke();
        tool=3; BeginStroke(1,new PointF(22,31),false); EndStroke();
        tool=1; BeginStroke(1,new PointF(1,-10),false); StrokeTo(new PointF(24,-10)); EndStroke();
        int count=map.Guards.Count;
        BeginStroke(1,new PointF(1,-10),true); EndStroke();
        if(count<2 || map.Guards.Count>=count) throw new Exception("Instance editing");
        string path=Path.Combine(dir,"test.sbl");
        map.Save(path); map.Save(path);
        var l=Level.Load(path);
        if(!map.Guards.SequenceEqual(l.Guards)||map.Spawn!=l.Spawn||map.Camp!=l.Camp||
            !map.Ground.SequenceEqual(l.Ground)||!map.Height.SequenceEqual(l.Height)) throw new Exception("Roundtrip");
        var blank=new Level();
        blank.Save(Path.Combine(dir,"blank.sbl"));
        for(int i=0;i<blank.Ground.Length;i++) blank.Ground[i]=2;
        blank.Save(Path.Combine(dir,"water.sbl"));
        var invalid=Path.Combine(dir,"truncated.sbl");
        File.WriteAllBytes(invalid,new byte[]{83,66,76,49});
        try { Level.Load(invalid); throw new Exception("Truncated file accepted"); }
        catch(EndOfStreamException) {}
    }
    [STAThread] static int Main(string[] args) {
        Application.EnableVisualStyles();
        using(var form=new Editor()) {
            if(args.Length==2 && args[0]=="--test") {
                try { form.Test(args[1]); return 0; }
                catch(Exception e) { File.WriteAllText(Path.Combine(args[1],"failure.txt"),e.ToString()); return 1; }
            }
            Application.Run(form);
        }
        return 0;
    }
}
