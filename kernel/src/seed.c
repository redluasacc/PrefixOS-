#include "kernel.h"

static void seed_write(const char *path, const char *text) {
    if (fs_lookup(path) < 0) {
        if (fs_create(path, FS_TYPE_FILE) != 0) {
            klog("ERR", "fs: cannot create %s", path);
            return;
        }
    }
    size_t len = strlen(text);
    if (fs_write_file(path, text, len, 0) < 0) {
        klog("ERR", "fs: cannot write %s", path);
        return;
    }
    klog("LOG", "fs: seeded %s (%u bytes)", path, (unsigned)len);
}

void fs_seed_defaults(void) {
    static const char *dirs[] = { "/bin", "/etc", "/home", "/home/root", "/tmp", "/dev", "/var", "/pkg", NULL };
    for (int i = 0; dirs[i]; i++) {
        if (fs_lookup(dirs[i]) < 0) {
            if (fs_create(dirs[i], FS_TYPE_DIR) == 0) klog("LOG", "fs: created directory %s", dirs[i]);
            else klog("WARN", "fs: could not create directory %s", dirs[i]);
        }
    }

    seed_write("/etc/motd",
        "PrefixOS 1.0 \"Aurora\" - terminal-only, from scratch.\n"
        "Try: help, pfetch, prefixinfo, ls, nano README.txt, cc hello.c, cpp hello.cpp,\n"
        "     csharp hello.cs, py hello.py, run hello.py, top, split-h, theme neon,\n"
        "     pkg list, or pfx pkg install <name>.\n");

    seed_write("/etc/banner", "Welcome to PrefixOS 1.0 (type 'help' for commands)\n");

    seed_write("/etc/passwd",
        "root:x:0:0:root:/home/root:/bin/psh\n"
        "guest:x:1000:1000:Guest:/home/root:/bin/psh\n");

    seed_write("/etc/prefixrc",
        "# /etc/prefixrc - system-wide PrefixOS shell configuration\n"
        "alias ll='ls -l'\n"
        "alias la='ls -la'\n"
        "alias ..='cd ..'\n"
        "alias cls='clear'\n"
        "alias info='prefixinfo'\n"
        "export EDITOR=nano\n");

    seed_write("/home/root/.prefixrc",
        "# ~/.prefixrc - loaded at every login by PrefixShell\n"
        "# Aliases\n"
        "alias ll='ls -l'\n"
        "alias la='ls -la'\n"
        "alias ..='cd ..'\n"
        "alias cls='clear'\n"
        "alias py3='py'\n"
        "alias fetch='pfetch'\n"
        "# Environment\n"
        "export EDITOR=nano\n"
        "export PKG_REPO=http://10.0.2.2:8000/pkgs\n"
        "# Color theme: dark, solarized, neon, amber, matrix, light\n"
        "theme dark\n"
        "# Key remapping: Ctrl+letter -> shell command (^K = Ctrl-K)\n"
        "# bind ^K clear\n"
        "# Greeting banner\n"
        "# banner Welcome back to PrefixOS\n");

    seed_write("/home/root/README.txt",
        "PrefixOS 1.0 \"Aurora\" quick tour\n"
        "===================================\n"
        "1. Type 'help' for all commands, or 'help <command>' for one command.\n"
        "2. Show the logo and system info: pfetch (alias: fetch).\n"
        "3. Edit this file: nano README.txt  (Ctrl-O saves, Ctrl-X exits).\n"
        "4. Run programs: cc hello.c | cpp hello.cpp | csharp hello.cs | py hello.py\n"
        "5. Interface: theme neon | layout split-h | layout split-v | top\n"
        "6. Network: ip | dhcp | ping example.com | dns example.com | wget http://example.com/\n"
        "7. Packages: pfx pkg install <name> | pkg list | pkg run <name>\n"
        "8. Boot logs: dmesg\n"
        "9. Install to disk: attach a disk, run 'install --yes' (erases /dev/hda).\n"
        "   It writes BIOS + UEFI boot loaders, a FAT16 EFI partition and a\n"
        "   PrefixFS snapshot that loads automatically on the next boot.\n"
        "   Live persistence: 'fdisk init' then 'umount /' saves a snapshot.\n"
        "10. Configure: ~/.prefixrc (alias, export, theme, banner, bind ^K ...).\n"
        "Language commands use built-in interpreters; see docs/SPEC.md for limits.\n");

    seed_write("/home/root/hello.c",
        "#include <stdio.h>\n"
        "\n"
        "int fib(int n) {\n"
        "    if (n < 2) return n;\n"
        "    return fib(n - 1) + fib(n - 2);\n"
        "}\n"
        "\n"
        "int main(void) {\n"
        "    printf(\"Hello from C!\\n\");\n"
        "    for (int i = 0; i < 10; i++) {\n"
        "        printf(\"fib(%d) = %d\\n\", i, fib(i));\n"
        "    }\n"
        "    int total = 0;\n"
        "    for (int i = 1; i <= 10; i++) total += i;\n"
        "    printf(\"sum(1..10) = %d\\n\", total);\n"
        "    return 0;\n"
        "}\n");

    seed_write("/home/root/hello.cpp",
        "#include <iostream>\n"
        "using namespace std;\n"
        "\n"
        "int main() {\n"
        "    cout << \"Hello from C++!\" << endl;\n"
        "    for (int i = 1; i <= 5; i++) {\n"
        "        cout << \"square(\" << i << \") = \" << i * i << endl;\n"
        "    }\n"
        "    return 0;\n"
        "}\n");

    seed_write("/home/root/hello.cs",
        "using System;\n"
        "\n"
        "namespace PrefixDemo {\n"
        "    public class Program {\n"
        "        public static void Main(string[] args) {\n"
        "            Console.WriteLine(\"Hello from C#!\");\n"
        "            int sum = 0;\n"
        "            for (int i = 1; i <= 10; i++) {\n"
        "                sum += i;\n"
        "                Console.Write(\"i=\");\n"
        "                Console.WriteLine(i);\n"
        "            }\n"
        "            Console.WriteLine(\"sum 1..10 = \" + str(sum));\n"
        "        }\n"
        "    }\n"
        "}\n");

    seed_write("/home/root/hello.py",
        "def fib(n):\n"
        "    if n < 2:\n"
        "        return n\n"
        "    return fib(n - 1) + fib(n - 2)\n"
        "\n"
        "def main():\n"
        "    print(\"Hello from Python!\")\n"
        "    for i in range(10):\n"
        "        print(\"fib\", i, \"=\", fib(i))\n"
        "    total = 0\n"
        "    for j in range(1, 11):\n"
        "        total += j\n"
        "    print(\"sum 1..10 =\", total)\n"
        "    if total == 55 and fib(10) == 55:\n"
        "        print(\"Python test passed\")\n"
        "\n"
        "if __name__ == \"__main__\":\n"
        "    main()\n");

    seed_write("/home/root/guess.py",
        "# A small Python-subset demo: FizzBuzz\n"
        "for n in range(1, 21):\n"
        "    if n % 15 == 0:\n"
        "        print(\"FizzBuzz\")\n"
        "    elif n % 3 == 0:\n"
        "        print(\"Fizz\")\n"
        "    elif n % 5 == 0:\n"
        "        print(\"Buzz\")\n"
        "    else:\n"
        "        print(n)\n");

    seed_write("/pkg/hello.pkg",
        "# PrefixOS package: hello (PrefixShell script)\n"
        "echo \"Hello from the hello package!\"\n"
        "echo \"Packages are PrefixShell scripts stored in /pkg and run with: pkg run hello\"\n"
        "echo \"Install new ones with: pkg install <name>  (from PKG_REPO)\"\n");
}
