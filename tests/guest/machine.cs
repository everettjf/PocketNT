// What a .NET program for any processor runs as when whoever starts it names a processor (start /machine).
using System;
using System.Diagnostics;
using System.Runtime.InteropServices;

static class Machine {
    [DllImport("kernel32")] static extern bool IsWow64Process2(IntPtr process, out ushort machine, out ushort native);
    [DllImport("kernel32")] static extern IntPtr GetCurrentProcess();

    static void Main(string[] args) {
        ushort machine, native;
        IsWow64Process2(GetCurrentProcess(), out machine, out native);
        Console.WriteLine("{0}: {1} bits, PROCESSOR_ARCHITECTURE {2}, wow {3:x}", args[0], IntPtr.Size * 8,
            Environment.GetEnvironmentVariable("PROCESSOR_ARCHITECTURE"), machine);
        if (args.Length < 3) return;  // and what it starts itself
        Process p = Process.Start(new ProcessStartInfo(args[1], args[2]) { UseShellExecute = false });
        p.WaitForExit();
    }
}
