using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Text;
using System.Threading;
using System.Windows.Forms;

namespace OpenNeverhood {
internal sealed class Launcher : Form {
    const int X=438, W=442, H=594, Width0=922;
    readonly string root=AppDomain.CurrentDomain.BaseDirectory;
    readonly string library;
    readonly Bitmap picture;
    readonly float z;
    readonly bool preview;
    readonly HashSet<string> installed=new HashSet<string>();
    readonly HashSet<string> parts=new HashSet<string>();
    string page="checking", source="", session="", state="empty";
    string task="", line="", note="", back="ready";
    bool hd=true, audio=true, nvidia, stopping;
    int percent;
    Key stopButton;
    string Kit { get {return Path.Combine(root,"app");} }
    bool Busy { get {return task!="";} }
    string Mode {get {
        if(!hd || installed.Count==0 || (!audio && installed.SetEquals(new[]{"sound"}))) return "original";
        return audio ? "hd" : "picture";
    } }

    [STAThread] public static void Main(string[] args) {
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        try {
            string folder=null;
            if (args.Length==2 && args[0]=="--library") folder=Path.GetFullPath(args[1]);
            else if (args.Length!=0 && !(args.Length==1 && args[0]=="--setup")) {
                MessageBox.Show("Open the launcher, or pass --library followed by a data folder.","OpenNeverhood");
                return;
            }
            using(var window=new Launcher(folder,0)) Application.Run(window);
        } catch(Exception e) {
            MessageBox.Show(e.Message,"OpenNeverhood",MessageBoxButtons.OK,MessageBoxIcon.Error);
        }
    }

    internal Launcher(string folder, float renderScale) {
        preview=renderScale>0;
        library=folder ?? Path.Combine(root,"OpenNeverhood Data");
        FormBorderStyle=FormBorderStyle.FixedSingle;
        MaximizeBox=false;
        StartPosition=FormStartPosition.CenterScreen;
        AutoScaleMode=AutoScaleMode.None;
        Text="OpenNeverhood";
        Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        BackColor=Ink.Paper;
        DoubleBuffered=true;
        AllowDrop=true;
        using (var image=Assembly.GetExecutingAssembly().GetManifestResourceStream("workshop.png"))
        using (var bmp=new Bitmap(image)) picture=new Bitmap(bmp);
        using (var g=CreateGraphics()) {
            var area=Screen.FromControl(this).WorkingArea;
            z=preview ? renderScale : Math.Max(.6f,Math.Min(g.DpiX/96f,
                Math.Min((area.Width-30f)/Width0,(area.Height-65f)/H)));
        }
        ClientSize=new Size(Px(Width0),Px(H));
        DragEnter+=delegate(object sender,DragEventArgs e) {
            if(!Busy && page=="setup" && e.Data.GetDataPresent(DataFormats.FileDrop))
                e.Effect=DragDropEffects.Copy;
        };
        DragDrop+=delegate(object sender,DragEventArgs e) {
            if(Busy || page!="setup") return;
            string[] files=e.Data.GetData(DataFormats.FileDrop) as string[];
            if(files==null || files.Length!=1) { Hint("Drop just one image, ZIP or folder."); return; }
            Choose(files[0]);
        };
        Shown+=delegate {if(!preview) Run("status");};
        FormClosing+=delegate(object sender,FormClosingEventArgs e) {
            if(!Busy) return;
            e.Cancel=true;
            if(task=="play") MessageBox.Show(this,"Close the game first.","OpenNeverhood");
            else if(task!="status" && MessageBox.Show(this,"Stop after the current step?",
                "OpenNeverhood",MessageBoxButtons.YesNo)==DialogResult.Yes) CancelJob();
        };
        DrawPage("checking");
    }

    protected override bool ShowWithoutActivation {get { return preview; }}
    protected override void Dispose(bool disposing) {
        if(disposing && picture!=null) picture.Dispose();
        base.Dispose(disposing);
    }
    int Px(int n) { return (int)Math.Round(n*z); }

    Key ButtonAt(string title,int x,int y,int w,int h,string kind,Action click,string detail="",bool selected=false) {
        Key b=new Key(title,kind,detail,z) {
            Bounds=new Rectangle(Px(X+x),Px(y),Px(w),Px(h)),
            TabIndex=Controls.Count, Selected=selected
        };
        if(kind=="pack" || kind=="check" || kind=="pick")
            b.AccessibleDescription=(selected?"Selected. ":"Not selected. ")+detail;
        b.Click+=delegate {click();};
        Controls.Add(b);
        if(kind=="main") AcceptButton=b;
        return b;
    }
    void DrawPage(string next) {
        SuspendLayout();
        page=next;
        AcceptButton=null;
        stopButton=null;
        while(Controls.Count>0) Controls[0].Dispose();
        if(page=="setup") {
            bool chosen=source!="";
            string primary=chosen || state!="empty" ? "Set up and play" : "Choose disc image";
            string basename=Path.GetFileName(source.TrimEnd('\\','/'));
            if(basename=="") basename=source;
            ButtonAt(chosen ? basename : "Drop your disc image here",0,236,W,92,
                "drop",PickFile,chosen ? "Click to choose another image" : "BIN, CUE, ISO or ZIP");
            ButtonAt("Choose a folder",0,340,215,43,"sub",PickFolder);
            ButtonAt("Paste a path",227,340,215,43,"sub",Paste);
            ButtonAt(primary,0,446,W,61,"main",delegate {
                if(source=="" && state=="empty") PickFile();
                else if(source=="") Run("install");
                else Run("install","--source",source);
            });
            if(state=="ready") ButtonAt("Back",0,537,80,36,"link",delegate{DrawPage("ready");});
            ButtonAt("How setup works",W-147,537,147,36,"link",delegate {HelpPage("setup");});
        } else if(page=="ready") {
            bool made=installed.Count!=0;
            bool sound=installed.Contains("sound");
            if(made) {
                ButtonAt("Original",0,206,215,46,"pick",delegate{hd=false;DrawPage("ready");},"",!hd);
                ButtonAt("HD",227,206,215,46,"pick",delegate{hd=true;DrawPage("ready");},"",hd);
                if(hd && sound && installed.Count>1) ButtonAt("Use restored sound",0,260,W,43,"check",
                    delegate{audio=!audio;DrawPage("ready");},"",audio);
            }
            ButtonAt("Play",0,320,W,62,"main",delegate {Run("play","--mode",Mode);});
            string summary=made ? String.Join("   /   ",new string[]{"graphics","movies","sound"}
                .Where(k=>installed.Contains(k)).Select(k=>LabelFor(k)))+" installed" :
                "Upscale artwork, movies and audio from your disc";
            ButtonAt(made ? "Manage HD packs" : "Make HD packs",0,402,W,68,"menu",Packs,summary);
            ButtonAt("Verify files",0,534,119,38,"link",delegate {Run("verify");});
            ButtonAt("Rebuild",151,534,112,38,"link",delegate{source=""; note=""; DrawPage("setup");});
            ButtonAt("Help & saves",W-134,534,134,38,"link",delegate{HelpPage("ready");});
        } else if(page=="packs") {
            PackKey("graphics","Artwork","2× textures and scene colours",174);
            PackKey("movies","Movies","4× films at the original frame rate",238);
            PackKey("sound","Sound","Voices, effects, music and film audio",302);
            ButtonAt("CPU",0,376,213,40,"pick",delegate{nvidia=false;DrawPage("packs");},"",!nvidia);
            ButtonAt("NVIDIA GPU",225,376,217,40,"pick",delegate{nvidia=true;DrawPage("packs");},"",nvidia);
            ButtonAt("Back",0,493,98,60,"sub",delegate{DrawPage("ready");});
            if(parts.Count!=0) ButtonAt("Download and build",110,493,W-110,61,"main",StartHD);
        } else if(page=="work") {
            if(task!="play" && task!="status")
                stopButton=ButtonAt(stopping ? "Stopping…" : "Stop after this step",0,449,W,48,"sub",CancelJob);
        } else if(page=="error") {
            ButtonAt("Go back",0,435,W,57,"main",delegate {
                // A previous pack can be ready even when the next one failed.
                if(lastAction=="hd") Run("status"); else DrawPage(back);
            });
            if(File.Exists(Path.Combine(library,"setup.log")))
                ButtonAt("View log",0,516,W,38,"link",delegate{OpenText(lastAction=="play"?"last-game.log":"setup.log");});
        } else if(page=="help") {
            ButtonAt("Back",0,478,112,50,"sub",delegate {DrawPage(back);});
            if(Directory.Exists(library)) ButtonAt("Open data folder",127,478,W-127,50,"sub",
                delegate {OpenPath(library);});
        }
        ResumeLayout();
        Invalidate();
    }
    void HelpPage(string previous) {back=previous; DrawPage("help");}
    static string LabelFor(string k) { return k=="graphics"?"Artwork":k=="sound"?"Sound":"Movies"; }
    void PackKey(string key,string title,string detail,int y) {
        bool done=installed.Contains(key);
        Key b=ButtonAt(title,0,y,W,60,"pack",delegate {
            if(done)return;
            if(!parts.Remove(key)) parts.Add(key);
            DrawPage("packs");
        },done ? "Installed" : detail,done || parts.Contains(key));
        if(done) b.Enabled=false;
    }
    void Packs() {
        parts.Clear();
        foreach(string k in new string[]{"graphics","movies","sound"})
            if(!installed.Contains(k))parts.Add(k);
        DrawPage("packs");
    }
    string Budget() {
        if(parts.Count==0)return installed.Count==3 ? "All three packs are installed." : "Select a pack to see the estimate.";
        bool film=parts.Contains("movies"), art=parts.Contains("graphics"), snd=parts.Contains("sound");
        double mb=(nvidia ? 2731 : 107) + 21 + (art || film ? 57 : 0) + (film || snd ? 115 : 0) + (snd ? 3280 : 0);
        int space=(nvidia?7:2) + (art?2:0) + (film?18:0) + (snd?7:0) + (film?6:art?4:2);
        string size=mb<1024 ? mb.ToString("0")+" MiB" : (Math.Ceiling(mb/102.4)/10).ToString("0.0")+" GiB";
        return "About "+size+" to download   ·   Allow "+space+" GiB free";
    }
    void StartHD() {
        string message=Budget()+"\n\nThis downloads tools and model weights from PyPI, PyTorch, GitHub and "+
            "Hugging Face as needed. No game files are sent. The work runs on this PC and can take hours"+
            (nvidia ? ". Choose CPU if CUDA is unavailable." : " or days on CPU.")+
            "\n\nYou can stop between items and resume with the same settings. Continue?";
        if(MessageBox.Show(this,message,"Build HD packs",MessageBoxButtons.OKCancel,
            MessageBoxIcon.Information)!=DialogResult.OK)return;
        var args=new List<string>(){"--download-components","--device",nvidia ? "cuda":"cpu","--parts"};
        args.AddRange(parts);
        Run("hd",args.ToArray());
    }

    void LabelAt(Graphics g, string s,int y,int h,float size,Color c,bool bold=false,bool wrap=false) {
        Ink.TextAt(g,s,X,y,W,h,size,c,bold,false,wrap);
    }
    void Title(Graphics g,string text) {
        LabelAt(g,text,120,49,30,Ink.Dark,true);
    }
    protected override void OnPaint(PaintEventArgs e) {
        Graphics g=e.Graphics;
        g.Clear(Ink.Paper);
        Ink.Smooth(g);
        g.ScaleTransform(z,z);
        g.InterpolationMode=InterpolationMode.HighQualityBicubic;
        g.DrawImage(picture,new Rectangle(-1,-1,398,H+2));
        using(var shade=new LinearGradientBrush(new RectangleF(395,0,10,H), Color.FromArgb(36,72,37,13),
                                                 Color.Transparent,0f))
            g.FillRectangle(shade,396,0,9,H);
        Ink.Logo(g,X+15,21,W-30);
        using(var p=new Pen(Ink.Sand,1.3f)) {
            g.DrawLine(p,X+1,102,X+206,102);
            g.DrawLine(p,X+236,102,X+W-1,102);
        }
        using(var b=new SolidBrush(Ink.Clay))
            g.FillEllipse(b,X+217,98,8,8);
        if(page=="setup") {
            Title(g,state=="empty"?"Set up your game":"Rebuild your player");
            LabelAt(g,"Use the original September 1996 US Windows disc.",171,26,17,Ink.Dark);
            LabelAt(g,"Setup checks your copy and builds the player offline.",197,24,16,Ink.Dust);
            if(note!="")LabelAt(g,note,388,51,14,Ink.Clay,true,true);
            else if(source!="") LabelAt(g,source,388,51,14,Ink.Dust,false,true);
            else LabelAt(g,state=="empty"?"Allow 1.1 GiB free. You can add HD packs later." :
                         "Leave the source blank to reuse your installed files.",390,46,15,Ink.Dust,false,true);
            if(state=="empty")LabelAt(g,"Your original stays untouched.",537,36,14,Ink.Dust);
        } else if(page=="ready") {
            Title(g,"Ready to play");
            LabelAt(g,"September 1996   ·   US Windows edition",169,26,16,Ink.Dust);
            if(installed.Count==0) {
                Ink.Disc(g,X+6,224,57);
                Ink.TextAt(g,"Original edition",X+80,215,W-91,36,20,Ink.Tea,true,false,false);
                Ink.TextAt(g,"Your copy is installed. No disc needed.",X+80,245,W-82,32,16,Ink.Dust,false,false,false);
            } else if(hd && installed.SetEquals(new[]{"sound"})) {
                LabelAt(g,"Original artwork and movies with restored sound",261,44,15,Ink.Dust);
            } else if(!hd || !installed.Contains("sound")) {
                LabelAt(g,hd?"Installed HD packs with original audio":"Original artwork, movies and sound",261,44,15,Ink.Dust);
            }
            LabelAt(g,note!=""?note:"F11 toggles fullscreen. Escape opens the menu.",478,50,14,
                    note!=""?Ink.Tea:Ink.Dust,false,true);
        } else if(page=="packs") {
            Title(g,"Choose your HD packs");
            LabelAt(g,Budget(),421,32,15,Ink.Dark,true);
            if(parts.Count>0) LabelAt(g,nvidia?"Requires CUDA. Allow several hours for a full set.":
                parts.Contains("movies") || parts.Contains("sound") ? "Movies and sound can take days on CPU." :
                "Allow several hours for CPU processing.",449,25,14,Ink.Dust);
        } else if(page=="checking") {
            Title(g,"Checking your installation");
        } else if(page=="work") {
            Title(g,task=="install"?"Setting up your game":task=="hd"?"Making your HD packs":
                     task=="verify"?"Checking your copy":"Opening the game");
            LabelAt(g,line,205,75,19,Ink.Dark,true,true);
            Ink.Plate(g,new RectangleF(X+1,300,W-2,24),12,Ink.Pale,Ink.Sand,1);
            if(percent>0) Ink.Plate(g,new RectangleF(X+3,302,Math.Max(6,(W-6)*percent/100f),20),
                     10,Ink.Tea,Ink.Tea,1);
            LabelAt(g,percent+"%",328,35,19,Ink.Tea,true);
            LabelAt(g,stopping?"Finishing the current item before stopping.":
                    task=="install"?"Your installation is activated after a test run.":
                    task=="hd"?"Completed items can be reused on the next run.":
                    "Your saved games stay in their own folder.",378,52,15,Ink.Dust,false,true);
        } else if(page=="error") {
            Title(g,"Something needs attention");
            LabelAt(g,line,179,211,17,Ink.Clay,false,true);
        } else if(page=="help") {
            Title(g,"How it works");
            LabelAt(g,"01    Bring your own copy",176,29,17,Ink.Tea,true);
            LabelAt(g,"Use a BIN, its single-track CUE, an ISO, a ZIP with one disc image or a complete game folder.",
                    207,53,16,Ink.Dark,false,true);
            LabelAt(g,"02    Build on this PC",272,29,17,Ink.Tea,true);
            LabelAt(g,"The original player builds offline. Optional HD recipes download tools, then process your copy locally.",
                    303,57,16,Ink.Dark,false,true);
            LabelAt(g,"03    Keep your saves",367,29,17,Ink.Tea,true);
            LabelAt(g,"Back up the Saves folder inside OpenNeverhood Data before moving or updating the launcher.",
                    397,57,16,Ink.Dark,false,true);
        }
    }
    void Hint(string text) {note=text; Invalidate();}
    void Choose(string path) {
        path=path.Trim().Trim('"');
        try {
            if(path.Length==0 || (!File.Exists(path) && !Directory.Exists(path))) {
                Hint("That file or folder could not be found."); return;
            }
            source=Path.GetFullPath(path);
            note="";
            DrawPage("setup");
        } catch(Exception e) {Hint(e.Message);}
    }
    void Paste() {
        try {
            if(Clipboard.ContainsText()) Choose(Clipboard.GetText());
            else Hint("Copy the path to a disc image or game folder first.");
        } catch(Exception e) { Hint(e.Message); }
    }
    protected override bool ProcessCmdKey(ref Message msg, Keys keys) {
        if(page=="setup" && keys==(Keys.Control | Keys.V)) {Paste(); return true;}
        return base.ProcessCmdKey(ref msg,keys);
    }
    void PickFile() {
        using(var open=new OpenFileDialog()) {
            open.Title="Select your original US disc image";
            open.Filter="Disc images and ZIP files|*.bin;*.cue;*.iso;*.zip|All files|*.*";
            open.RestoreDirectory=true;
            if(open.ShowDialog(this)==DialogResult.OK) Choose(open.FileName);
        }
    }
    void PickFolder() {
        using(var open=new FolderBrowserDialog()) {
            open.Description="Select the disc root or folder with NHC.EXE and the seven BLB files";
            open.ShowNewFolderButton=false;
            if(open.ShowDialog(this)==DialogResult.OK) Choose(open.SelectedPath);
        }
    }
    void OpenPath(string path) {
        try {Process.Start(new ProcessStartInfo(path){UseShellExecute=true});}
        catch(Exception e) {MessageBox.Show(this,e.Message,Text);}
    }
    void OpenText(string name) {
        try {Process.Start(new ProcessStartInfo(Path.Combine(Environment.SystemDirectory,"notepad.exe"),
                            Quote(Path.Combine(library,name))){UseShellExecute=false});}
        catch(Exception e) {MessageBox.Show(this,e.Message,Text);}
    }

    internal static string Quote(string s) {
        // CommandLineToArgvW quoting, including drive roots and trailing slashes.
        var result=new StringBuilder("\"");
        int slash=0;
        foreach (char c in s) {
            if(c=='\\') {slash++;continue;}
            result.Append('\\',c=='"' ? 2*slash+1 : slash);
            slash=0;
            result.Append(c);
        }
        return result.Append('\\',slash*2).Append('"').ToString();
    }

    bool autoPlay;
    string failure="", lastAction="";
    void Run(string action,params string[] argv) {
        if(Busy)return;
        string python=Path.Combine(Kit,@"python\python.exe");
        if(!File.Exists(python) || !File.Exists(Path.Combine(Kit,"first_run.py"))) {
            back="setup";
            line="Extract the whole ZIP to a writable folder. Keep the app folder beside OpenNeverhood.exe.";
            DrawPage("error");
            return;
        }
        session=Guid.NewGuid().ToString("N");
        task=action;
        stopping=false;
        percent=0;
        line="Starting…";
        failure="";
        if(action!="status") {
            back=page;
            DrawPage("work");
        }
        var args=new List<string>{"-I","-B","-u","-X","utf8",Path.Combine(Kit,"first_run.py"),
            action,"--library",library,"--session",session};
        args.AddRange(argv);
        var cmd=new ProcessStartInfo(python,String.Join(" ",args.Select(Quote))) {
            CreateNoWindow=true, UseShellExecute=false, WorkingDirectory=Kit,
            StandardOutputEncoding=Encoding.UTF8, StandardErrorEncoding=Encoding.UTF8,
            RedirectStandardOutput=true, RedirectStandardError=true
        };
        string win=Environment.GetFolderPath(Environment.SpecialFolder.Windows);
        cmd.EnvironmentVariables["PATH"]=Path.Combine(Kit,"bin")+";"+Environment.SystemDirectory+";"+win;
        foreach(var name in new string[]{"NH_CAPTURE","NH_CAPTURE_SOURCE","NH_INPUT","NH_FRAMES",
                "NH_HEADLESS","ONH_TRACE","ONH_TRACE_SOUND","PYTHONHOME","PYTHONPATH",
                "ONH_WORKSHOP_PROGRESS","ONH_WORKSHOP_CANCEL"}) cmd.EnvironmentVariables.Remove(name);
        ThreadPool.QueueUserWorkItem(delegate {
            int code=1;
            string last="";
            try {
                using(var process=new Process()) {
                    process.StartInfo=cmd;
                    process.ErrorDataReceived+=delegate(object sender,DataReceivedEventArgs e) {
                        if(!String.IsNullOrWhiteSpace(e.Data))last=e.Data;
                    };
                    process.Start();
                    process.BeginErrorReadLine();
                    for(;;) {
                        string raw=process.StandardOutput.ReadLine();
                        if(raw==null)break;
                        string[] data=raw.Split('\t');
                        BeginInvoke((Action)(() => HandleLine(data)));
                    }
                    process.WaitForExit();
                    code=process.ExitCode;
                }
            } catch(Exception e) {last=e.Message;}
            BeginInvoke((Action)(() => Finished(code,last)));
        });
    }
    void HandleLine(string[] v) {
        if(v.Length>=3 && v[0]=="progress") {
            line=v[2];
            int value;
            if(Int32.TryParse(v[1],out value)) percent=Math.Max(0,Math.Min(100,value));
            Invalidate(new Rectangle(Px(X),Px(190),Px(W),Px(246)));
        } else if(v.Length>=2 && (v[0]=="error" || v[0]=="stopped")) {
            failure=v[1];
        } else if(v.Length>=3 && v[0]=="state") {
            state=v[1];
            installed.Clear();
            if(v[2]!="normal")foreach(string key in v[2].Split(',')) installed.Add(key);
        } else if(v[0]=="started") Hide();
    }
    void CancelJob() {
        if(stopping || !Busy || task=="play" || task=="status")return;
        try {
            Directory.CreateDirectory(library);
            File.WriteAllText(Path.Combine(library,"cancel-"+session),"");
            stopping=true;
            if(stopButton!=null) {stopButton.Text="Stopping…"; stopButton.Enabled=false;}
            Invalidate();
        } catch(Exception e) {MessageBox.Show(this,e.Message,Text);}
    }
    void Finished(int code,string last) {
        if(!Visible)Show();
        lastAction=task;
        task="";
        if(code==2 && stopping) {
            note="Stopped. You can resume from the completed items.";
            Run("status");
            return;
        }
        if(code!=0) {
            autoPlay=false;
            line=failure!="" ? failure : (last!="" ? last : "Check the data folder and try again.");
            if(lastAction=="status" || back=="checking" || back=="work")back="setup";
            DrawPage("error");
            return;
        }
        if(lastAction=="status") {
            if(state=="previous")note="This player needs an update. Reuse the installed files below.";
            DrawPage(state=="ready"?"ready":"setup");
            if(autoPlay && state=="ready") {
                autoPlay=false;
                // The offscreen integration test boots the real player for
                // 57 frames in a separate profile instead of opening a window.
                Run(preview?"test":"play","--mode",Mode);
            }
        } else if(lastAction=="install") {
            source="";
            note="";
            autoPlay=true;
            Run("status");
        } else if(lastAction=="hd") {
            note="Your HD packs are ready.";
            hd=audio=true;
            Run("status");
        } else {
            note=lastAction=="verify"?"The player, originals and installed packs passed verification.":"";
            DrawPage("ready");
        }
    }
}
}
