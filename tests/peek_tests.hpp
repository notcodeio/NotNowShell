#pragma once
// Unit checks for peek_model.hpp (the quick preview).
#include "../src/peek_model.hpp"

template <class Check> void runPeekTests(Check check) {
    using namespace peek;
    check(leaf(L"C:\\dev\\a.txt") == L"a.txt" && leaf(L"C:\\dev\\folder\\") == L"folder" && leaf(L"a.txt") == L"a.txt" && parent(L"C:\\dev\\a.txt") == L"C:\\dev\\" &&
              parent(L"C:\\dev\\folder\\") == L"C:\\dev\\" && parent(L"a.txt").empty(),
          "peek: leaf and parent of a path, with or without a trailing slash");
    check(extension(L"C:\\x\\Photo.JPG") == L".jpg" && extension(L"C:\\x\\.gitignore").empty() && extension(L"noext").empty() && extension(L"a.tar.gz") == L".gz",
          "peek: the extension is lower case and a dot file has none");
    check(classify(L"a.PNG", false) == Kind::Image && classify(L"a.webp", false) == Kind::Image && classify(L"a.dng", false) == Kind::Image && classify(L"a.cr2", false) == Kind::Image &&
              classify(L"a.cpp", false) == Kind::Text && classify(L"a.ps1", false) == Kind::Text &&
              classify(L"a.pdf", false) == Kind::Pdf && classify(L"a.mp4", false) == Kind::Media && classify(L"a.zip", false) == Kind::Archive && classify(L"a.xyz", false) == Kind::Other &&
              classify(L"C:\\dev", true) == Kind::Folder && classify(L"C:\\x\\CMakeLists.txt", false) == Kind::Text && classify(L"C:\\x\\Makefile", false) == Kind::Text,
          "peek: what kind of preview a file gets");
    check(classify(L"a.png", true) == Kind::Folder, "peek: a folder named like a picture is a folder");
    check(typeName(L"a.cpp", Kind::Text, true) == L"C++" && typeName(L"a.png", Kind::Image, false) == L"PNG" && typeName(L"a.txt", Kind::Text, true) == L"Текст" &&
              typeName(L"a.xyz", Kind::Other, false) == L"XYZ" && typeName(L"README", Kind::Other, false) == L"File" && typeName(L"C:\\d", Kind::Folder, true) == L"Папка",
          "peek: short type names");
    check(sizeText(0, false) == L"0 B" && sizeText(1023, true) == L"1023 Б" && sizeText(1536, false) == L"1.5 KB" && sizeText(2516582, true) == L"2,4 МБ" &&
              sizeText(5ull << 30, false) == L"5.0 GB" && sizeText(300ull << 20, false) == L"300 MB",
          "peek: sizes, decimal comma in Russian");
    check(filesText(1, true) == L"1 файл" && filesText(3, true) == L"3 файла" && filesText(5, true) == L"5 файлов" && filesText(11, true) == L"11 файлов" && filesText(22, true) == L"22 файла" &&
              filesText(1, false) == L"1 file" && filesText(0, false) == L"0 files",
          "peek: file counts in both languages");

    check(familyOf(L"a.cpp") == Family::CLike && familyOf(L"a.py") == Family::Hash && familyOf(L"a.json") == Family::Json && familyOf(L"a.html") == Family::Markup &&
              familyOf(L"a.txt") == Family::Plain && familyOf(L"C:\\x\\CMakeLists.txt") == Family::Hash,
          "peek: colouring family by file");
    bool block = false;
    auto spans = highlight(Family::CLike, L"int x = 42; // note", block);
    bool sawKeyword = false, sawNumber = false, sawComment = false;
    for (auto& s : spans) {
        sawKeyword |= s.token == Token::Keyword && s.start == 0 && s.length == 3;
        sawNumber |= s.token == Token::Number && s.start == 8 && s.length == 2;
        sawComment |= s.token == Token::Comment && s.start == 12;
    }
    check(sawKeyword && sawNumber && sawComment && !block, "peek: C-like line: keyword, number and a trailing comment");
    size_t covered = 0;
    for (auto& s : spans) covered += s.length;
    check(covered == std::wstring(L"int x = 42; // note").size(), "peek: the spans of a line cover it exactly");
    spans = highlight(Family::CLike, L"auto s = \"a // not a comment\"; /* start", block);
    bool string = false, tail = false;
    for (auto& s : spans) {
        string |= s.token == Token::String && s.length == 20;
        tail |= s.token == Token::Comment && s.start == 31;
    }
    check(string && tail && block, "peek: a comment mark inside a string is no comment, an open block comment carries on");
    spans = highlight(Family::CLike, L"still inside */ int y;", block);
    check(!block && !spans.empty() && spans[0].token == Token::Comment && spans[0].start == 0 && spans[0].length == 15, "peek: the block comment ends on the next line");
    block = false;
    spans = highlight(Family::Hash, L"def f(): # python", block);
    bool hashComment = false, def = false;
    for (auto& s : spans) {
        hashComment |= s.token == Token::Comment && s.start == 9;
        def |= s.token == Token::Keyword && s.start == 0 && s.length == 3;
    }
    check(hashComment && def, "peek: hash comments and keywords of scripts");
    spans = highlight(Family::Json, L"  \"ok\": true, \"n\": -5", block);
    bool jsonString = false, jsonTrue = false, jsonNumber = false;
    for (auto& s : spans) {
        jsonString |= s.token == Token::String && s.length == 4;
        jsonTrue |= s.token == Token::Keyword;
        jsonNumber |= s.token == Token::Number;
    }
    check(jsonString && jsonTrue && jsonNumber, "peek: JSON strings, literals and numbers");
    spans = highlight(Family::Markup, L"<a href=\"x\">link</a> <!-- c -->", block);
    check(spans.size() >= 4 && spans[0].token == Token::Keyword && spans.back().token == Token::Comment, "peek: markup tags and comments");
    spans = highlight(Family::Plain, L"anything // goes", block);
    check(spans.size() == 1 && spans[0].length == 16 && spans[0].token == Token::Plain, "peek: plain text is left alone");
    spans = highlight(Family::CLike, L"", block);
    check(spans.empty(), "peek: an empty line has no spans");

    check(classify(L"a.docx", false) == Kind::Document && classify(L"a.xlsx", false) == Kind::Document && classify(L"a.rtf", false) == Kind::Document && classify(L"a.zip", false) == Kind::Archive &&
              classify(L"a.epub", false) == Kind::Archive && classify(L"a.tgz", false) == Kind::Archive && typeName(L"a.docx", Kind::Document, false) == L"Word" && typeName(L"a.7z", Kind::Archive, false) == L"7-Zip",
          "peek: documents and archives are kinds of their own");
    const unsigned char sample[] = "Hello world\n\x01\x02\x03\x04\x05XYZ";
    auto hex = hexLines(sample, 20, 16);
    check(hex.size() == 2 && hex[0] == L"00000010  48 65 6C 6C 6F 20 77 6F  72 6C 64 0A 01 02 03 04  |Hello world.....|" && hex[1].rfind(L"00000020  05 58 59 5A ", 0) == 0 && hex[1].find(L"|.XYZ|") != std::wstring::npos,
          "peek: hex dump lines with offset, bytes and characters");
    check(hexLines(nullptr, 0).empty(), "peek: nothing to dump");
    check(rtfText("{\\rtf1\\ansi{\\fonttbl{\\f0 Arial;}}{\\colortbl;\\red0;}\\f0\\fs24 Hello \\b bold\\b0  world\\par Second\\tab line\\par}") == L"Hello bold world\nSecond\tline\n",
          "peek: rtf text without fonts, colours and control words");
    check(rtfText("{\\rtf1\\ansi\\ansicpg1251 \\'cf\\'f0\\'e8 \\u1055?\\u8212? x {\\*\\generator Word;}\\\\ \\{ok\\}}") == L"При П— x \\ {ok}", "peek: rtf code page, unicode escapes and escaped characters");
    check(naturalLess(L"file2", L"file10") && !naturalLess(L"file10", L"file2") && naturalLess(L"A", L"b") && naturalLess(L"a1", L"A2") && !naturalLess(L"same", L"SAME") &&
              naturalLess(L"img007", L"img10") && naturalLess(L"a", L"ab"),
          "peek: natural order ignores case and compares numbers by value");
    std::vector<Neighbour> list = {{L"b.txt", false}, {L"Zdir", true}, {L"a10.png", false}, {L"a2.png", false}, {L"adir", true}};
    sortNeighbours(list);
    check(list[0].name == L"adir" && list[1].name == L"Zdir" && list[2].name == L"a2.png" && list[3].name == L"a10.png" && list[4].name == L"b.txt",
          "peek: neighbours sorted folders first, then files in natural order");
    int at = indexOf(list, L"A10.PNG");
    check(at == 3 && indexOf(list, L"missing") == -1, "peek: a neighbour is found by name ignoring case");
    check(stepped(at, 1, 5) == 4 && stepped(4, 1, 5) == 0 && stepped(0, -1, 5) == 4 && stepped(-1, 1, 5) == -1 && stepped(0, 1, 0) == -1, "peek: stepping wraps around the list");

    check(fitScale(4000, 2000, 800, 600) == 0.2 && fitScale(100, 50, 800, 600) == 1.0 && fitScale(100, 50, 800, 600, 2.0) == 2.0 && fitScale(0, 0, 800, 600) == 1.0 &&
              fitScale(4000, 2000, 800, 600, 100.0) == 0.2 * 8.0,
          "peek: a picture fits its box, small ones stay at 1:1, zoom is limited");
}
