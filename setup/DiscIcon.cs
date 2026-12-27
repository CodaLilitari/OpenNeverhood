// Developer-only utility. Draw the same disc as the Browse button to an ICO.
using System;
using System.Collections.Generic;
using System.Drawing;
using System.Drawing.Imaging;
using System.IO;

namespace OpenNeverhood {
internal class DiscIcon {
    public static void Main(string[] args) {
        int[] sizes={16,24,32,48,64,128,256};
        using (var file=new BinaryWriter(File.Open(args[0],FileMode.CreateNew))) {
            file.Write((short)0); file.Write((short)1); file.Write((short)sizes.Length);
            var data=new List<byte[]>();
            int offset=6+sizes.Length*16;
            foreach (int s in sizes) {
                using (var bmp=new Bitmap(s,s))
                using (var g=Graphics.FromImage(bmp))
                using (var ms=new MemoryStream()) {
                    Ink.Smooth(g);
                    Ink.Disc(g,0,0,s);
                    bmp.Save(ms,ImageFormat.Png);
                    data.Add(ms.ToArray());
                    file.Write((byte)s); file.Write((byte)s); file.Write((short)0);
                    file.Write((short)1); file.Write((short)32);
                    file.Write((int)ms.Length); file.Write(offset);
                    offset+=(int)ms.Length;
                }
            }
            foreach (byte[] image in data) file.Write(image);
        }
    }
}
}
