/* AuroraOS - files that come with a new installation (all original text and music) */
#include "desktop.h"

const char *default_files[][2] = {
    { "/Home/Documents/Welcome.txt",
      "Welcome to AuroraOS!\n"
      "\n"
      "AuroraOS is a hobby operating system written from scratch: its own kernel,\n"
      "drivers, graphics, window manager and apps.\n"
      "\n"
      "Things to try:\n"
      "  - Press the Windows key and type the name of an app.\n"
      "  - Drag a window to the left or right edge of the screen to snap it.\n"
      "  - Hover over a window's maximize button to pick a snap layout.\n"
      "  - Open Settings > Personalization to switch to the dark theme.\n"
      "  - Open Terminal and type \"help\".\n"
      "  - Play some music in Media Player.\n"
      "\n"
      "Files you save are kept on the disk when AuroraOS is installed.\n"
      "When you run AuroraOS from the installation disc, changes are lost at restart.\n" },
    { "/Home/Documents/Keyboard shortcuts.txt",
      "Keyboard shortcuts\n"
      "==================\n"
      "\n"
      "Win            Open or close Start (type to search)\n"
      "Win+E          Files\n"
      "Win+I          Settings\n"
      "Win+A          Quick settings\n"
      "Win+N          Notifications and calendar\n"
      "Win+D          Show the desktop\n"
      "Win+L          Lock\n"
      "Win+Z          Snap layouts\n"
      "Win+Arrows     Snap, maximize, restore or minimize the window\n"
      "Alt+Tab        Switch windows\n"
      "Alt+F4         Close the window\n"
      "\n"
      "In Notes: Ctrl+S save, Ctrl+A select all, Ctrl+C copy, Ctrl+X cut, Ctrl+V paste.\n" },
    { "/Home/Documents/Shopping list.txt",
      "- rice\n- miso\n- green tea\n- apples\n- batteries for the keyboard\n" },
    { "/Home/Desktop/Read me.txt",
      "Files you put in /Home/Desktop are just files for now.\n"
      "Desktop icons for them will come in a later version.\n" },
    { "/Home/Sites/index.html",
      "<html><head><title>My first page</title></head><body>\n"
      "<h1>Hello from AuroraOS</h1>\n"
      "<p>This page is a file on your computer: <b>/Home/Sites/index.html</b>. "
      "Open it in <b>Notes</b>, change it, save it, then press Reload in the Browser.</p>\n"
      "<h2>What works</h2>\n"
      "<ul><li>Headings, paragraphs, <b>bold text</b> and lists</li>"
      "<li>Links to other pages, like <a href=\"about.html\">about.html</a></li>"
      "<li>Pictures: <img src=\"/Home/Pictures/Dunes.qoi\" width=\"320\"></li></ul>\n"
      "<p><a href=\"aurora://home\">Back to the start page</a></p>\n"
      "</body></html>\n" },
    { "/Home/Sites/about.html",
      "<html><head><title>About this site</title></head><body>\n"
      "<h1>About</h1>\n"
      "<p>The AuroraOS browser understands a small part of HTML. "
      "There is no network driver yet, so it can only open pages stored on this computer.</p>\n"
      "<pre>&lt;h1&gt;Title&lt;/h1&gt;\n&lt;p&gt;Some text&lt;/p&gt;</pre>\n"
      "<p><a href=\"index.html\">Back</a></p>\n"
      "</body></html>\n" },
    { "/Home/Music/Morning Light.tune",
      "title: Morning Light\n"
      "tempo: 104\n"
      "track: lead soft\n"
      "E5 1 G5 1 A5 2 G5 1 E5 1 D5 2\n"
      "C5 1 D5 1 E5 1 G5 1 E5 4\n"
      "E5 1 G5 1 A5 2 C6 1 B5 1 A5 2\n"
      "G5 1 E5 1 D5 1 E5 1 C5 4\n"
      "A4 1 C5 1 D5 2 E5 1 D5 1 C5 2\n"
      "D5 1 E5 1 G5 1 A5 1 G5 4\n"
      "E5 1 D5 1 C5 2 D5 1 E5 1 G5 2\n"
      "A5 1 G5 1 E5 1 D5 1 C5 4\n"
      "track: bass tri\n"
      "C3 4 G2 4 A2 4 E2 4 F2 4 C3 4 F2 4 G2 4\n"
      "A2 4 E2 4 F2 4 G2 4 C3 4 A2 4 F2 4 C3 4\n" },
    { "/Home/Music/Northern Waltz.tune",
      "title: Northern Waltz\n"
      "tempo: 132\n"
      "track: lead soft\n"
      "A4 2 C5 1 E5 3 D5 2 C5 1 B4 3\n"
      "C5 2 E5 1 A5 3 G5 2 F5 1 E5 3\n"
      "F5 2 E5 1 D5 3 E5 2 D5 1 C5 3\n"
      "B4 2 C5 1 D5 2 B4 1 A4 6\n"
      "E5 2 F5 1 G5 3 F5 2 E5 1 D5 3\n"
      "C5 2 D5 1 E5 3 D5 2 C5 1 B4 3\n"
      "A4 2 B4 1 C5 3 D5 2 E5 1 F5 3\n"
      "E5 2 D5 1 B4 2 G#4 1 A4 6\n"
      "track: bass tri\n"
      "A2 1 E3 1 A3 1 A2 1 E3 1 A3 1 G2 1 D3 1 G3 1 G2 1 D3 1 G3 1\n"
      "A2 1 E3 1 A3 1 A2 1 E3 1 A3 1 C3 1 G3 1 C4 1 C3 1 G3 1 C4 1\n"
      "D3 1 A3 1 D4 1 D3 1 A3 1 D4 1 A2 1 E3 1 A3 1 A2 1 E3 1 A3 1\n"
      "E2 1 B2 1 E3 1 E2 1 B2 1 E3 1 A2 1 E3 1 A3 1 A2 1 E3 1 A3 1\n"
      "C3 1 G3 1 C4 1 C3 1 G3 1 C4 1 G2 1 D3 1 G3 1 G2 1 D3 1 G3 1\n"
      "A2 1 E3 1 A3 1 A2 1 E3 1 A3 1 E2 1 B2 1 E3 1 E2 1 B2 1 E3 1\n"
      "F2 1 C3 1 F3 1 F2 1 C3 1 F3 1 D3 1 A3 1 D4 1 D3 1 A3 1 D4 1\n"
      "E2 1 B2 1 E3 1 E2 1 B2 1 E3 1 A2 1 E3 1 A3 1 A2 3\n" },
    { "/Home/Music/Pixel Parade.tune",
      "title: Pixel Parade\n"
      "tempo: 150\n"
      "track: lead square\n"
      "C5 1 C5 1 G5 1 G5 1 E5 2 C5 2\n"
      "D5 1 E5 1 F5 1 D5 1 G5 4\n"
      "F5 1 F5 1 A5 1 F5 1 E5 2 G5 2\n"
      "D5 1 C5 1 D5 1 E5 1 C5 4\n"
      "E5 1 G5 1 C6 2 B5 1 A5 1 G5 2\n"
      "A5 1 G5 1 F5 1 E5 1 D5 4\n"
      "C5 1 E5 1 G5 1 C6 1 B5 1 G5 1 D5 2\n"
      "E5 1 D5 1 B4 1 D5 1 C5 4\n"
      "track: bass tri\n"
      "C3 1 C4 1 G2 1 G3 1 C3 1 C4 1 G2 1 G3 1\n"
      "G2 1 G3 1 D3 1 D4 1 G2 1 G3 1 B2 1 G3 1\n"
      "F2 1 F3 1 C3 1 C4 1 C3 1 C4 1 E3 1 C4 1\n"
      "G2 1 G3 1 G2 1 B2 1 C3 1 G3 1 C3 1 E3 1\n"
      "C3 1 C4 1 E3 1 C4 1 F2 1 F3 1 E3 1 C4 1\n"
      "F2 1 F3 1 A2 1 F3 1 G2 1 G3 1 B2 1 G3 1\n"
      "C3 1 C4 1 E3 1 G3 1 G2 1 G3 1 B2 1 D3 1\n"
      "G2 1 G3 1 G2 1 B2 1 C3 2 C3 2\n" },
    { 0, 0 },
};

/* built-in browser pages */
const char *page_home =
    "<html><head><title>Start page</title></head><body>"
    "<h1>AuroraOS Browser</h1>"
    "<p>Welcome! This browser shows pages stored on your computer.</p>"
    "<h2>Pages on this computer</h2>"
    "<ul><li><a href=\"file:/Home/Sites/index.html\">My first page</a> (/Home/Sites/index.html)</li>"
    "<li><a href=\"aurora://help\">Help and tips</a></li>"
    "<li><a href=\"aurora://about\">About AuroraOS</a></li></ul>"
    "<h2>About the internet</h2>"
    "<p>AuroraOS does not have a network driver yet, so web sites such as "
    "<a href=\"https://example.com\">https://example.com</a> cannot be opened. "
    "Networking is planned for a future version.</p>"
    "</body></html>";

const char *page_help =
    "<html><head><title>Help</title></head><body>"
    "<h1>Help and tips</h1>"
    "<h2>Windows</h2>"
    "<ul><li>Drag the title bar to move a window. Drag an edge to resize it.</li>"
    "<li>Double-click the title bar to maximize.</li>"
    "<li>Drag a window to the screen edge, or press Win+Left / Win+Right, to snap it.</li>"
    "<li>Hover over the maximize button for more layouts.</li></ul>"
    "<h2>Files</h2>"
    "<ul><li>Your files live in /Home. Deleted files go to the Trash.</li>"
    "<li>Double-click a file to open it with the right app.</li>"
    "<li>Press F2 to rename and Delete to move to the Trash.</li></ul>"
    "<h2>Terminal</h2>"
    "<p>Type <b>help</b> to see the commands, for example <b>ls</b>, <b>cd</b>, <b>cat</b> and <b>open</b>.</p>"
    "<p><a href=\"aurora://home\">Back to the start page</a></p>"
    "</body></html>";
