// Test-only entry point compiled separately. Render the controls in memory.
// No desktop capture, dialogs, disc picker, network calls or live game profile.
using System;
using System.Collections.Generic;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Windows.Forms;

namespace OpenNeverhood {
internal class Probe {
    const BindingFlags Access=BindingFlags.Instance|BindingFlags.NonPublic;
    static Launcher form;
    static void Set(string name,object value) {typeof(Launcher).GetField(name,Access).SetValue(form,value);}
    static void Page(string name) {typeof(Launcher).GetMethod("DrawPage",Access).Invoke(form,new object[]{name});}
    static void Render(string dest,string tag,params string[] labels) {
        var controls=form.Controls.Cast<Key>().ToList();
        foreach(var title in labels)
            if(!controls.Any(x=>x.Text==title))throw new Exception("Missing button "+title);
        foreach(var button in controls) {
            if(!form.ClientRectangle.Contains(button.Bounds))throw new Exception("Clipping "+button.Text);
            foreach(var other in controls)if(other!=button && other.Bounds.IntersectsWith(button.Bounds))
                throw new Exception("Overlap "+button.Text);
        }
        using(var img=new Bitmap(form.ClientSize.Width,form.ClientSize.Height)) {
            form.Refresh();
            Application.DoEvents();
            form.DrawToBitmap(img,form.ClientRectangle);
            img.Save(Path.Combine(dest,tag+".png"),System.Drawing.Imaging.ImageFormat.Png);
        }
        Console.WriteLine(tag+"  "+controls.Count);
    }
    [STAThread] public static void Main(string[] args) {
        if(args.Length!=1 || !Path.IsPathRooted(args[0]))throw new Exception("Use a fresh external directory.");
        for(DirectoryInfo d=new DirectoryInfo(args[0]); d!=null; d=d.Parent)
            if(Directory.Exists(Path.Combine(d.FullName,".git")) || File.Exists(Path.Combine(d.FullName,".git")))
                throw new Exception("Keep output outside the checkout.");
        if(Directory.Exists(args[0]))throw new Exception("Choose a new folder.");
        Directory.CreateDirectory(args[0]);
        if(Launcher.Quote(@"D:\")!="\"D:\\\\\"")throw new Exception("Root paths must work.");
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        foreach(float zoom in new float[]{1,.8f,1.5f}) {
            using(form=new Launcher(Path.Combine(args[0],"Example"),zoom)) {
                form.FormBorderStyle=FormBorderStyle.None;
                form.ShowInTaskbar=false;
                form.Opacity=0;
                form.Show();
                Application.DoEvents();
                string prefix=(zoom==1?"":(zoom*100).ToString()+"-");
                Page("setup");
                Render(args[0],prefix+"start","Choose disc image","Choose a folder","Paste a path");
                Set("source",@"D:\My games\The Neverhood (USA).cue");
                Page("setup");
                Render(args[0],prefix+"selected","Set up and play");
                Set("task","install"); Set("line","Building the player  ·  32 of 53"); Set("percent",70);
                Page("work"); Render(args[0],prefix+"work","Stop after this step");
                Set("state","ready"); Set("task",""); Page("ready");
                Render(args[0],prefix+"ready","Play","Make HD packs");
                typeof(Launcher).GetMethod("Packs",Access).Invoke(form,null);
                Render(args[0],prefix+"packs","Download and build","NVIDIA GPU");
                var items=(HashSet<string>)typeof(Launcher).GetField("installed",Access).GetValue(form);
                items.Add("sound");
                Page("ready"); Render(args[0],prefix+"sound","Original","HD","Play");
                items.UnionWith(new string[]{"movies","graphics","sound"});
                Page("ready"); Render(args[0],prefix+"play","Original","HD","Use restored sound");
                Page("help"); Render(args[0],prefix+"help","Back");
                Set("line","The executable does not match the September 1996 US disc. Choose your original CD image.");
                Page("error"); Render(args[0],prefix+"error","Go back");
            }
        }
    }
}
}
