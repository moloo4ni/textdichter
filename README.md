# Textdichter

A light, simple and clean Markdown editor for the desktop.
CommonMark only.

## Principles

- **Plain text stays plain.** Pure `.md` files, no hidden metadata. Encoding
  and line endings are kept as they were.
- **Honest CommonMark.** Rendered by the reference implementation,
  [cmark](https://github.com/commonmark/cmark). Tables, task lists and other
  extensions stay plain text, as the spec says.
- **One document, one window.** No tabs, no extra windows: opening a file
  replaces the current one. Friendly to tiling window managers.
- **You decide when to save.** No autosave; unsaved changes are marked with `•`.
  While there are unsaved changes, a copy of the text is kept in the editor's
  state folder (`~/.local/state/textdichter/` on Linux) and removed when you
  save or discard them. After a crash, it is offered the next time the
  document is opened.
- **Native and light.** Qt Widgets and cmark, no web engine.

## Interface

A menu bar and a single column of text, 80 characters wide, in two modes
(`Ctrl+/`):

- **Code** — the Markdown source, with the markup dimmed.
- **Preview** — the rendered document, read-only.

Switching keeps your place in the document. The status bar shows the file
name, the word count and the mode. The text zooms with `Ctrl++` and `Ctrl+-`
(`Ctrl+Shift+0` resets).

## Editing

- The **Format** menu and the right-click menu hold bold, italic, code, links,
  headings, quotes, lists and code blocks. Applying a format again removes it.
- With nothing selected, a format inserts a pair of markers to type between;
  applied again at their end, it steps out of them.
- Lists and quotes continue on Enter; Tab and Shift+Tab nest list items.
- Pasting a URL over a selection turns it into a link.
- Find and replace: `Ctrl+F`, `Ctrl+H`.

## Files

- Recent files in **File → Open Recent**.
- **File → Export as HTML** saves a complete HTML page; **Edit → Copy as HTML**
  copies the rendered selection, or the whole document.
- **File → Print** prints the rendered document, to paper or to PDF through
  the print dialog.

## Platforms

| Platform | State |
|---|---|
| Linux x86_64, glibc or musl | Supported. Built and tested in CI; the release tarball. |
| FreeBSD x86_64 | Built and tested in CI. Build it from source. |
| macOS (Apple silicon) | Built and tested in CI with Homebrew's Qt. No app bundle; not tried by hand on a desktop. |
| Windows x64 | Not supported yet. |
| Other systems and architectures | Not tested. |

"Built and tested in CI" means: compiled with warnings as errors, the unit
tests, an install and a start without a display. It is no substitute for
trying the editor on a real desktop.

## Installing on Linux

Take the tarball and its `.sha256` from the
[latest release](https://github.com/moloo4ni/textdichter/releases/latest):

```sh
sha256sum -c textdichter-*-linux-x86_64.tar.gz.sha256
tar -xzf textdichter-*-linux-x86_64.tar.gz --strip-components=1 -C ~/.local
```

The tarball runs with the Qt 6.8 or newer (with Qt Svg) that your distribution
provides, so it follows your theme; cmark is built in. It is made on Debian 13.
For another architecture, build from source.

## Building

Clone the repository (or take its source archive from a release tag), then
install the dependencies. You need Clang, CMake 3.21 or newer, Ninja, Qt 6.7 or newer (Widgets,
PrintSupport and Svg; LinguistTools and Test for translations and tests) and
[cmark](https://github.com/commonmark/cmark). The Qt version is the lowest that
has the translation commands used here.

```sh
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++
cmake --build build
ctest --test-dir build --output-on-failure
./build/textdichter [file.md]
```

On Linux and FreeBSD, `sudo cmake --install build` adds the editor to the
application menu and makes it open `.md` files.

### macOS

```sh
brew install qt cmark cmake ninja pkgconf
PKG_CONFIG_PATH="$(brew --prefix cmark)/lib/pkgconfig" cmake -B build -G Ninja \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_PREFIX_PATH="$(brew --prefix qt)"
cmake --build build && ctest --test-dir build --output-on-failure
./build/textdichter
```

### FreeBSD

```sh
pkg install qt6-base qt6-svg qt6-tools qt6-translations cmark cmake ninja pkgconf
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=/usr/bin/clang++
cmake --build build && ctest --test-dir build --output-on-failure
```

## License

[MPL-2.0](LICENSE)
