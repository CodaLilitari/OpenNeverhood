// Original launcher artwork and controls for OpenNeverhood. Target .NET Framework 4.8.
using System;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.Windows.Forms;

namespace OpenNeverhood {
internal static class Ink {
    internal static Color C(int rgb) { return Color.FromArgb(unchecked((int)0xff000000) | rgb); }
    internal static readonly Color Paper = C(0xfff3da), White = C(0xfffbf0), Tea = C(0x135858),
        Dark = C(0x233d39), Wine = C(0x55221a), Clay = C(0xba4027), Dust = C(0x685344),
        Sand = C(0xd8b990), Pale = C(0xe9dbc0);

    internal static void Smooth(Graphics g) {
        g.SmoothingMode = SmoothingMode.AntiAlias;
        g.PixelOffsetMode = PixelOffsetMode.HighQuality;
        g.TextRenderingHint = TextRenderingHint.AntiAliasGridFit;
    }
    internal static GraphicsPath Round(RectangleF r, float radius) {
        GraphicsPath p = new GraphicsPath();
        float d = Math.Min(Math.Min(r.Width,r.Height),radius*2);
        p.AddArc(r.X,r.Y,d,d,180,90);
        p.AddArc(r.Right-d,r.Y,d,d,270,90);
        p.AddArc(r.Right-d,r.Bottom-d,d,d,0,90);
        p.AddArc(r.X,r.Bottom-d,d,d,90,90);
        p.CloseFigure();
        return p;
    }
    internal static void Plate(Graphics g, RectangleF box, float radius, Color fill, Color line, float w) {
        using (GraphicsPath p = Round(box,radius))
        using (Brush b = new SolidBrush(fill))
        using (Pen pen = new Pen(line, w)) {
            g.FillPath(b,p);
            if (w>0) g.DrawPath(pen,p);
        }
    }
    internal static void TextAt(Graphics g,string text, float x, float y, float width, float height,
                                float size, Color color, bool bold, bool center, bool wrap) {
        using (Font f = new Font("Segoe UI",size, bold ? FontStyle.Bold : FontStyle.Regular,GraphicsUnit.Pixel))
        using (Brush b = new SolidBrush(color))
        using (StringFormat sf = new StringFormat()) {
            sf.Alignment = center ? StringAlignment.Center : StringAlignment.Near;
            sf.LineAlignment = StringAlignment.Center;
            sf.Trimming = StringTrimming.EllipsisCharacter;
            if (!wrap) sf.FormatFlags |= StringFormatFlags.NoWrap;
            g.DrawString(text,f,b,new RectangleF(x,y,width,height),sf);
        }
    }

    // A compact hand-lettered wordmark. Split the ink at the capital N.
    internal static void Logo(Graphics g, float x, float y, float width) {
        const string name = "OpenNeverhood";
        float[] rotations = { -6, 3, -4, 2, -3, 5, -4, 1, -4, 3, -3, 2, -4 };
        float[] bumps = { 0, -1, 1, -1, 0, -2, 0, -1, 1, 0, -2, 1, -1 };
        float advance = 0;
        var shapes = new GraphicsPath[name.Length];
        using (var face = new FontFamily("Segoe UI Black")) {
            for (int i=0; i<name.Length; i++) {
                var p = new GraphicsPath();
                shapes[i]=p;
                p.AddString(name[i].ToString(),face,0,54,new PointF(0,0),StringFormat.GenericTypographic);
                RectangleF r=p.GetBounds();
                using (var m=new Matrix()) {
                    m.Translate(advance-r.X,bumps[i]);
                    m.RotateAt(rotations[i],new PointF(r.X+r.Width/2,r.Y+r.Height/2));
                    p.Transform(m);
                }
                advance+=r.Width+(i==3 ? 6 : 2.7f);
            }
        }
        GraphicsState saved=g.Save();
        g.TranslateTransform(x,y);
        g.ScaleTransform(width/advance,width/advance);
        for (int i=0; i<shapes.Length; i++) {
            using (var p=shapes[i])
            using (var b = new SolidBrush(i<4 ? C(0xce4a2b) : Tea))
            using (var shadow=new Pen(C(0xf0cf9a),3.5f) { LineJoin=LineJoin.Round })
            using (var edge=new Pen(i<4 ? C(0xa43822) : C(0x104545),1.3f) {LineJoin=LineJoin.Round}) {
                g.TranslateTransform(0.8f,2);
                g.DrawPath(shadow,p);
                g.TranslateTransform(-0.8f,-2);
                g.DrawPath(edge,p);
                g.FillPath(b,p);
            }
        }
        g.Restore(saved);
    }

    internal static void Disc(Graphics g, float x, float y, float size) {
        GraphicsState saved=g.Save();
        g.TranslateTransform(x,y);
        g.ScaleTransform(size/64,size/64);
        using (Brush b=new SolidBrush(C(0xd8b68b))) g.FillEllipse(b,3,5,60,60);
        using (var b = new LinearGradientBrush(new RectangleF(2,2,60,60),
                                              C(0xf4ddb7),C(0x6ac0ba),43f)) {
            b.InterpolationColors=new ColorBlend {
                Colors = new Color[] {C(0x9bcac1),C(0xfff0b2),C(0xf19c75),C(0xe6a7b4),C(0x87babd),C(0xfbffe9)},
                Positions = new float[]{0,.23f,.41f,.60f,.76f,1}
            };
            g.FillEllipse(b,2,2,60,60);
        }
        using (var shine = new SolidBrush(Color.FromArgb(136,255,255,235))) {
            g.FillPie(shine,3,3,58,58,-63,26);
            g.FillPie(shine,3,3,58,58,117,26);
        }
        using (var p=new Pen(Tea,2.2f)) {
            g.DrawEllipse(p,2,2,60,60);
            g.DrawEllipse(p,21,21,22,22);
            using (Brush b=new SolidBrush(White)) g.FillEllipse(b,26,26,12,12);
            g.DrawEllipse(p,26,26,12,12);
        }
        g.Restore(saved);
    }

    internal static void Arrow(Graphics g, float x, float y, Color color) {
        using (var p = new Pen(color,2.7f)) {
            p.LineJoin = LineJoin.Round;
            p.StartCap = p.EndCap = LineCap.Round;
            g.DrawLines(p,new PointF[]{new PointF(x-4,y-6),new PointF(x+2,y),new PointF(x-4,y+6)});
        }
    }
}

// Use real Windows buttons for keyboard navigation, screen readers and focus.
internal sealed class Key : Button {
    internal string Kind, Detail;
    internal float Zoom;
    internal bool Selected=false;
    private bool hover, press;

    internal Key(string label, string kind, string detail, float zoom) {
        Text=label;
        Detail=detail;
        Zoom=zoom;
        Kind=kind;
        AccessibleName=label;
        AccessibleDescription=detail;
        FlatStyle=FlatStyle.Flat;
        TabStop=true;
        Cursor=Cursors.Hand;
        DoubleBuffered=true;
        BackColor=Ink.Paper;
        UseMnemonic=false;
        UseVisualStyleBackColor=false;
    }
    protected override void OnMouseEnter(EventArgs e) { hover=true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { hover=press=false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnMouseDown(MouseEventArgs e) { press=e.Button==MouseButtons.Left; Invalidate(); base.OnMouseDown(e); }
    protected override void OnMouseUp(MouseEventArgs e) { press=false; Invalidate(); base.OnMouseUp(e); }
    protected override void OnGotFocus(EventArgs e) { Invalidate(); base.OnGotFocus(e); }
    protected override void OnLostFocus(EventArgs e) { Invalidate(); base.OnLostFocus(e); }
    protected override void OnPaint(PaintEventArgs e) {
        Graphics g=e.Graphics;
        Ink.Smooth(g);
        g.Clear(Ink.Paper);
        g.ScaleTransform(Zoom,Zoom);
        float w=Width/Zoom, h=Height/Zoom;
        RectangleF box=new RectangleF(1.5f,1.5f,w-3,h-3);
        bool hot=hover && Enabled;
        Color ink = Enabled ? Ink.Tea : Ink.Dust;
        if (Kind=="main") {
            box.Height-=4;
            Ink.Plate(g,new RectangleF(box.X,5,box.Width,box.Height),17,Ink.Wine,Ink.Wine,1);
            if (press) box.Y+=3;
            Ink.Plate(g,box,17,hot ? Ink.C(0xd34b29) : Ink.Clay,Ink.Wine,1.8f);
            using (var p=new Pen(Ink.C(0xf8864a),1.5f))
                g.DrawLine(p,18,box.Y+3,w-18,box.Y+3);
            Ink.TextAt(g,Text,5,box.Y-1,w-15,box.Height,19,Ink.White,true,true,false);
            Ink.Arrow(g,w-26,box.Y+box.Height/2,Ink.White);
        } else if (Kind=="drop") {
            Ink.Plate(g,box,17,hot ? Ink.C(0xffecb7) : Ink.White,Ink.Sand,1);
            using(var p=new Pen(hot ? Ink.Clay : Ink.C(0xc19b68),1.4f))
            using(var path=Ink.Round(new RectangleF(7,7,w-14,h-14),12)) {
                p.DashPattern=new float[]{5,4};
                g.DrawPath(p,path);
            }
            Ink.Disc(g,24,(h-59)/2,58);
            Ink.TextAt(g,Text,95,13,w-114,31,17,Ink.Dark,true,false,false);
            Ink.TextAt(g,Detail,95,43,w-117,29,14,Ink.Dust,false,false,false);
        } else if (Kind=="link") {
            Ink.TextAt(g,Text,1,0,w-2,h,14,hot ? Ink.Clay : ink,true,true,false);
            if (hot) using(var p=new Pen(Ink.Clay,1)) g.DrawLine(p,w*.3f,h-4,w*.7f,h-4);
        } else if (Kind=="pack" || Kind=="check" || Kind=="menu") {
            Ink.Plate(g,box,12,hot ? Ink.C(0xffedb9) : Ink.White,hot ? ink : Ink.Sand,1.3f);
            bool large=Kind!="check";
            if (Kind!="menu") {
                Ink.Plate(g,new RectangleF(16,h/2-10,20,20),6,Selected ? ink : Ink.Paper,ink,1.6f);
                if (Selected) using (var pen=new Pen(Ink.White,2.3f)) {
                    pen.LineJoin=LineJoin.Round;
                    g.DrawLines(pen,new PointF[]{new PointF(20,h/2),new PointF(25,h/2+5),new PointF(32,h/2-5)});
                }
            } else Ink.Arrow(g,w-23,h/2,ink);
            float offset=Kind=="menu" ? 17 : 50;
            Ink.TextAt(g,Text,offset,large ? 3 : 0,w-offset-15,large ? 27 : h,16,Ink.Dark,true,false,false);
            if (large) Ink.TextAt(g,Detail,offset,27,w-offset-22,h-33,13,Ink.Dust,false,false,false);
        } else {
            bool pick=Kind=="pick" && Selected;
            Ink.Plate(g,box,12,pick ? ink : (hot ? Ink.C(0xffebb6) : Ink.White),
                      hot || pick ? ink : Ink.Sand,1.5f);
            Ink.TextAt(g,Text,3,0,w-6,h-1,15,pick ? Ink.White : ink,true,true,false);
        }
        if (Focused && ShowFocusCues) {
            using (var p=new Pen(Kind=="main" || Kind=="pick" && Selected ? Ink.White : Ink.Clay,1.5f)) {
                p.DashStyle=DashStyle.Dot;
                g.DrawRectangle(p,10,8,w-20,h-20);
            }
        }
    }
}
}
