// Owner-only smoke test of the packaged launcher. Compile this separately
// beside OpenNeverhood.exe in a fresh extraction, outside version control.
using System;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Threading;
using System.Windows.Forms;

internal class LauncherInstall {
    const BindingFlags Access = BindingFlags.NonPublic | BindingFlags.Instance;
    static Type launcher;
    static Form form;
    static string Field(string key) {
        return (string)launcher.GetField(key, Access).GetValue(form);
    }
    static void Invoke(string name, params object[] args) {
        launcher.GetMethod(name, Access).Invoke(form, args);
    }
    static void WaitFor(string expected, string finished) {
        var clock=Stopwatch.StartNew();
        string previous="";
        do {
            Application.DoEvents();
            if (Field("line")!=previous) {
                previous=Field("line");
                Console.WriteLine(previous);
            }
            if (clock.Elapsed.TotalMinutes>30)
                throw new TimeoutException("See setup.log in the test library.");
            Thread.Sleep(25);
        } while (Field("task")!="");
        if (Field("page")!=expected || Field("lastAction")!=finished)
            throw new InvalidOperationException(Field("page")+" after "+Field("lastAction"));
    }
    static void Click(string name) {
        var button=form.Controls.OfType<Button>().Single(b=>b.Text==name);
        if(!button.Enabled) throw new InvalidOperationException("Disabled: "+name);
        button.PerformClick();
    }
    [STAThread] static int Main(string[] args) {
        if(args.Length!=1 || !Path.IsPathRooted(args[0]))
            throw new ArgumentException("Supply an absolute path to your original disc or game folder.");
        Application.EnableVisualStyles();
        Application.SetCompatibleTextRenderingDefault(false);
        string here=AppDomain.CurrentDomain.BaseDirectory;
        string library=Path.Combine(here,"OpenNeverhood Data");
        for (var dir=new DirectoryInfo(here); dir!=null; dir=dir.Parent) {
            string git=Path.Combine(dir.FullName,".git");
            if(Directory.Exists(git) || File.Exists(git)) throw new ArgumentException("Choose a folder outside Git.");
        }
        if(Directory.Exists(library)) throw new ArgumentException("Use a new kit extraction.");
        launcher=Assembly.LoadFrom(Path.Combine(here,"OpenNeverhood.exe")).GetType("OpenNeverhood.Launcher",true);
        using(form=(Form)Activator.CreateInstance(launcher,Access|BindingFlags.Public,
                                                   null,new object[]{library,1f},null)) {
            form.Opacity=0;
            form.ShowInTaskbar=false;
            form.Show();
            Invoke("Run","status",new string[0]);
            WaitFor("setup","status");
            Invoke("Choose",args[0]);
            Click("Set up and play");
            WaitFor("ready","test");
            if(!File.Exists(Path.Combine(library,"last-game.log"))) throw new Exception("No test launch.");
            string active=Path.Combine(library,"active.json");
            byte[] before=File.ReadAllBytes(active);
            Click("Verify files");
            WaitFor("ready","verify");
            Click("Make HD packs");
            Click("NVIDIA GPU");
            Click("Movies");
            Click("Sound");
            Console.WriteLine(launcher.GetMethod("Budget",Access).Invoke(form,null));
            Click("Back");
            Click("Rebuild");
            Invoke("Choose",Path.Combine(here,"app","bin"));
            Click("Set up and play");
            WaitFor("error","install");
            if(!before.SequenceEqual(File.ReadAllBytes(active))) throw new Exception("Rollback failed.");
            Click("Go back");
            Click("Back");
            Invoke("Run","test",new[]{"--mode","original"});
            WaitFor("ready","test");
            if(Directory.Exists(Path.Combine(library,"Saves"))) throw new Exception("Unexpected saves.");
        }
        Console.WriteLine("PASS first run, private launch, verify, HD selection, rollback and relaunch");
        return 0;
    }
}
