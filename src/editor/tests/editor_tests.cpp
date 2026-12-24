#include "../display_config.h"
#include "../file_utils.h"
#include "../help_document.h"
#include "../lua_completion.h"
#include "../lua_highlighter.h"
#include "../lua_symbols.h"
#include "../project_package.h"
#include "../text_document.h"
#include "../text_editor.h"
#include "../text_search.h"

#include <cstdio>
#include <cstring>

#if defined(_WIN32)
#include <direct.h>
#include <process.h>
#define TEST_MKDIR(path) _mkdir(path)
#define TEST_RMDIR(path) _rmdir(path)
#define TEST_PROCESS_ID() _getpid()
#else
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#define TEST_MKDIR(path) mkdir((path), 0755)
#define TEST_RMDIR(path) rmdir(path)
#define TEST_PROCESS_ID() getpid()
#endif

using namespace editor;
typedef irr::core::stringc stringc;

static int g_checks = 0;
static int g_failures = 0;

static void check(bool condition, const char *expression, int line)
{
  ++g_checks;
  if (!condition)
  {
    ++g_failures;
    printf("FAIL line %d: %s\n", line, expression);
  }
}

static void checkText(const char *actual, const char *expected, int line, const char *expression)
{
  ++g_checks;
  if (!actual || !expected || strcmp(actual, expected) != 0)
  {
    ++g_failures;
    printf("FAIL line %d: %s: expected [%s], got [%s]\n", line, expression,
           expected ? expected : "(null)", actual ? actual : "(null)");
  }
}

static void checkPos(const TextPosition &actual, int expectedLine, int expectedColumn, int sourceLine, const char *expression)
{
  ++g_checks;
  if (actual.line != expectedLine || actual.column != expectedColumn)
  {
    ++g_failures;
    printf("FAIL line %d: %s: expected (%d,%d), got (%d,%d)\n", sourceLine, expression,
           expectedLine, expectedColumn, actual.line, actual.column);
  }
}

#define CHECK(expr) check((expr), #expr, __LINE__)
#define CHECK_TEXT(actual, expected) checkText((actual), (expected), __LINE__, #actual)
#define CHECK_POS(actual, line, column) checkPos((actual), (line), (column), __LINE__, #actual)

static void testDocumentBasics()
{
  TextDocument doc;
  CHECK(doc.lineCount() == 1);
  CHECK_TEXT(doc.getText().c_str(), "");
  CHECK_POS(doc.endPosition(), 0, 0);
  CHECK(doc.isValid(TextPosition(0, 0)));
  CHECK(!doc.isValid(TextPosition(0, 1)));

  TextPosition pos = doc.insert(TextPosition(0, 0), "abc");
  CHECK_POS(pos, 0, 3);
  CHECK_TEXT(doc.line(0).c_str(), "abc");

  pos = doc.insert(TextPosition(0, 1), "\nXY");
  CHECK_POS(pos, 1, 2);
  CHECK(doc.lineCount() == 2);
  CHECK_TEXT(doc.line(0).c_str(), "a");
  CHECK_TEXT(doc.line(1).c_str(), "XYbc");
  CHECK_TEXT(doc.getText().c_str(), "a\nXYbc");

  CHECK_TEXT(doc.textInRange(TextPosition(0, 1), TextPosition(1, 1)).c_str(), "\nX");
  CHECK_TEXT(doc.textInRange(TextPosition(1, 0), TextPosition(1, 4)).c_str(), "XYbc");
  CHECK_TEXT(doc.textInRange(TextPosition(1, 4), TextPosition(0, 0)).c_str(), "a\nXYbc");

  doc.erase(TextPosition(0, 1), TextPosition(1, 1));
  CHECK_TEXT(doc.getText().c_str(), "aYbc");
  CHECK(doc.lineCount() == 1);

  doc.erase(TextPosition(0, 1), TextPosition(0, 3));
  CHECK_TEXT(doc.getText().c_str(), "ac");

  doc.erase(TextPosition(0, 0), TextPosition(0, 99));
  CHECK_TEXT(doc.getText().c_str(), "");
  CHECK(doc.lineCount() == 1);
  CHECK_POS(doc.endPosition(), 0, 0);

  doc.insert(TextPosition(5, 5), "a\r\nb\rc");
  CHECK_TEXT(doc.getText().c_str(), "a\nb\nc");
  CHECK(doc.lineCount() == 3);
  CHECK_TEXT(doc.line(1).c_str(), "b");

  unsigned int rev = doc.revision();
  doc.erase(TextPosition(0, 0), TextPosition(0, 0));
  CHECK(doc.revision() == rev);
}

static void testDocumentLineEndings()
{
  TextDocument doc;
  doc.loadText("one\r\ntwo\r\n");
  CHECK(doc.lineEnding() == LINE_ENDING_CRLF);
  CHECK(doc.lineCount() == 3);
  CHECK_TEXT(doc.line(0).c_str(), "one");
  CHECK_TEXT(doc.line(1).c_str(), "two");
  CHECK_TEXT(doc.line(2).c_str(), "");
  CHECK_TEXT(doc.getText().c_str(), "one\r\ntwo\r\n");

  doc.insert(TextPosition(1, 0), "X\nY");
  CHECK(doc.lineEnding() == LINE_ENDING_CRLF);
  CHECK_TEXT(doc.getText().c_str(), "one\r\nX\r\nYtwo\r\n");

  TextDocument lf;
  lf.loadText("a\nb");
  CHECK(lf.lineEnding() == LINE_ENDING_LF);
  CHECK(lf.lineCount() == 2);
  CHECK_TEXT(lf.getText().c_str(), "a\nb");
  lf.setLineEnding(LINE_ENDING_CRLF);
  CHECK_TEXT(lf.getText().c_str(), "a\r\nb");
  lf.setLineEnding(LINE_ENDING_LF);
  CHECK_TEXT(lf.getText().c_str(), "a\nb");

  TextDocument cr;
  cr.loadText("a\rb");
  CHECK(cr.lineEnding() == LINE_ENDING_CR);
  CHECK(cr.lineCount() == 2);
  CHECK_TEXT(cr.getText().c_str(), "a\rb");

  TextDocument empty;
  empty.loadText("");
  CHECK(empty.lineCount() == 1);
  CHECK_TEXT(empty.getText().c_str(), "");
  CHECK(empty.lineEnding() == LINE_ENDING_LF);
}

static void testVisualColumns()
{
  TextDocument doc;
  doc.loadText("\tx\nab\tc");
  CHECK(doc.visualColumn(0, 0, 4) == 0);
  CHECK(doc.visualColumn(0, 1, 4) == 4);
  CHECK(doc.visualColumn(0, 2, 4) == 5);
  CHECK(doc.visualColumn(1, 0, 4) == 0);
  CHECK(doc.visualColumn(1, 2, 4) == 2);
  CHECK(doc.visualColumn(1, 3, 4) == 4);
  CHECK(doc.visualColumn(1, 4, 4) == 5);

  CHECK(doc.columnAtVisualColumn(0, 0, 4) == 0);
  CHECK(doc.columnAtVisualColumn(0, 3, 4) == 0);
  CHECK(doc.columnAtVisualColumn(0, 4, 4) == 1);
  CHECK(doc.columnAtVisualColumn(0, 5, 4) == 2);
  CHECK(doc.columnAtVisualColumn(0, 99, 4) == 2);
  CHECK(doc.columnAtVisualColumn(1, 2, 4) == 2);
  CHECK(doc.columnAtVisualColumn(1, 3, 4) == 2);
  CHECK(doc.columnAtVisualColumn(1, 4, 4) == 3);
  CHECK(doc.columnAtVisualColumn(1, 99, 4) == 4);

  CHECK(doc.maxVisualColumn(4) == 5);
  CHECK(doc.maxVisualColumn(8) == 9);
  TextDocument empty;
  CHECK(empty.maxVisualColumn(4) == 0);
}

static void testEditorTypingAndUndo()
{
  TextEditor ed;
  CHECK(!ed.isDirty());
  CHECK(!ed.canUndo());
  CHECK(!ed.canRedo());
  CHECK(!ed.hasSelection());
  CHECK_POS(ed.cursor(), 0, 0);

  ed.typeText("ab");
  CHECK_TEXT(ed.document().getText().c_str(), "ab");
  CHECK_POS(ed.cursor(), 0, 2);
  CHECK(ed.isDirty());

  ed.typeText("c");
  CHECK_TEXT(ed.document().getText().c_str(), "abc");
  CHECK_POS(ed.cursor(), 0, 3);

  ed.moveLeft();
  CHECK_POS(ed.cursor(), 0, 2);
  ed.typeText("X");
  CHECK_TEXT(ed.document().getText().c_str(), "abXc");
  CHECK_POS(ed.cursor(), 0, 3);

  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "abc");
  CHECK_POS(ed.cursor(), 0, 2);
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "");
  CHECK_POS(ed.cursor(), 0, 0);
  CHECK(!ed.canUndo());
  CHECK(ed.canRedo());

  ed.redo();
  CHECK_TEXT(ed.document().getText().c_str(), "abc");
  CHECK_POS(ed.cursor(), 0, 3);
  ed.redo();
  CHECK_TEXT(ed.document().getText().c_str(), "abXc");
  CHECK_POS(ed.cursor(), 0, 3);
  CHECK(!ed.canRedo());
  ed.undo();
  ed.typeText("Y");
  CHECK(!ed.canRedo());
  CHECK_TEXT(ed.document().getText().c_str(), "abYc");
}

static void testDirtyState()
{
  TextEditor ed;
  ed.loadText("hello");
  CHECK(!ed.isDirty());
  ed.moveDocumentEnd();
  ed.typeText("!");
  CHECK(ed.isDirty());
  ed.markSaved();
  CHECK(!ed.isDirty());

  ed.typeText("?");
  CHECK(ed.isDirty());
  ed.undo();
  CHECK(!ed.isDirty());
  CHECK_TEXT(ed.document().getText().c_str(), "hello!");
  ed.redo();
  CHECK(ed.isDirty());
  CHECK_TEXT(ed.document().getText().c_str(), "hello!?");

  ed.undo();
  ed.undo();
  CHECK(ed.isDirty());
  CHECK_TEXT(ed.document().getText().c_str(), "hello");
  CHECK(ed.canRedo());
  ed.typeText("!");
  CHECK(!ed.canRedo());
  CHECK_TEXT(ed.document().getText().c_str(), "hello!");
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "hello");
}

static void testSelectionAndGroupedEdits()
{
  TextEditor ed;
  ed.loadText("hello world");
  ed.setSelection(TextPosition(0, 11), TextPosition(0, 6));
  CHECK(ed.hasSelection());
  CHECK_POS(ed.selectionStart(), 0, 6);
  CHECK_POS(ed.selectionEnd(), 0, 11);
  CHECK_TEXT(ed.selectedText().c_str(), "world");

  ed.insertText("there");
  CHECK_TEXT(ed.document().getText().c_str(), "hello there");
  CHECK_POS(ed.cursor(), 0, 11);
  CHECK(!ed.hasSelection());

  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "hello world");
  CHECK(ed.hasSelection());
  CHECK_POS(ed.cursor(), 0, 6);
  CHECK_POS(ed.anchor(), 0, 11);
  CHECK_TEXT(ed.selectedText().c_str(), "world");

  ed.redo();
  CHECK_TEXT(ed.document().getText().c_str(), "hello there");
  CHECK(!ed.hasSelection());

  ed.selectAll();
  ed.insertText("a\r\nb\rc");
  CHECK_TEXT(ed.document().getText().c_str(), "a\nb\nc");
  CHECK(ed.document().lineCount() == 3);
  CHECK_POS(ed.cursor(), 2, 1);
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "hello there");
  ed.redo();
  CHECK_TEXT(ed.document().getText().c_str(), "a\nb\nc");

  ed.clear();
  ed.typeText("abc");
  ed.setCursor(TextPosition(0, 1));
  ed.insertNewline();
  CHECK_TEXT(ed.document().getText().c_str(), "a\nbc");
  CHECK_POS(ed.cursor(), 1, 0);
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "abc");
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "");

  ed.loadText("abc");
  ed.setSelection(TextPosition(0, 0), TextPosition(0, 1));
  ed.deleteBackward();
  CHECK_TEXT(ed.document().getText().c_str(), "bc");
  CHECK_POS(ed.cursor(), 0, 0);
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "abc");
  CHECK(ed.hasSelection());
  CHECK_TEXT(ed.selectedText().c_str(), "a");
}

static void testDeleteRuns()
{
  TextEditor ed;
  ed.loadText("ab\ncd");
  ed.moveDocumentEnd();
  ed.deleteBackward();
  CHECK_TEXT(ed.document().getText().c_str(), "ab\nc");
  CHECK_POS(ed.cursor(), 1, 1);
  ed.deleteBackward();
  CHECK_TEXT(ed.document().getText().c_str(), "ab\n");
  CHECK_POS(ed.cursor(), 1, 0);
  ed.deleteBackward();
  CHECK_TEXT(ed.document().getText().c_str(), "ab");
  CHECK_POS(ed.cursor(), 0, 2);
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "ab\ncd");
  CHECK_POS(ed.cursor(), 1, 2);
  ed.redo();
  CHECK_TEXT(ed.document().getText().c_str(), "ab");
  CHECK_POS(ed.cursor(), 0, 2);

  ed.loadText("ab\ncd");
  ed.setCursor(TextPosition(0, 0));
  ed.deleteForward();
  CHECK_TEXT(ed.document().getText().c_str(), "b\ncd");
  ed.deleteForward();
  CHECK_TEXT(ed.document().getText().c_str(), "\ncd");
  ed.deleteForward();
  CHECK_TEXT(ed.document().getText().c_str(), "cd");
  CHECK_POS(ed.cursor(), 0, 0);
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "ab\ncd");
  CHECK_POS(ed.cursor(), 0, 0);

  ed.loadText("foo bar baz");
  ed.setCursor(TextPosition(0, 11));
  ed.deleteWordBackward();
  CHECK_TEXT(ed.document().getText().c_str(), "foo bar ");
  CHECK_POS(ed.cursor(), 0, 8);
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "foo bar baz");
  ed.setCursor(TextPosition(0, 4));
  ed.deleteWordForward();
  CHECK_TEXT(ed.document().getText().c_str(), "foo  baz");
  CHECK_POS(ed.cursor(), 0, 4);
}

static void testNavigation()
{
  TextEditor ed;
  ed.loadText("abc\ndef\nghi");
  ed.moveRight();
  CHECK_POS(ed.cursor(), 0, 1);
  ed.moveDown();
  CHECK_POS(ed.cursor(), 1, 1);
  ed.moveDown();
  CHECK_POS(ed.cursor(), 2, 1);
  ed.moveUp();
  CHECK_POS(ed.cursor(), 1, 1);
  ed.moveRight();
  ed.moveRight();
  CHECK_POS(ed.cursor(), 1, 3);
  ed.moveDown();
  CHECK_POS(ed.cursor(), 2, 3);
  ed.moveLeft();
  ed.moveRight();
  CHECK_POS(ed.cursor(), 2, 3);

  ed.loadText("abcdef\nx\nabcdef");
  ed.setCursor(TextPosition(0, 5));
  ed.moveDown();
  CHECK_POS(ed.cursor(), 1, 1);
  ed.moveDown();
  CHECK_POS(ed.cursor(), 2, 5);
  ed.moveRight();
  ed.moveUp();
  CHECK_POS(ed.cursor(), 1, 1);

  ed.loadText("\tx\n12345678");
  ed.setCursor(TextPosition(0, 2));
  ed.moveDown();
  CHECK_POS(ed.cursor(), 1, 5);
  ed.moveUp();
  CHECK_POS(ed.cursor(), 0, 2);

  ed.loadText("abc\ndef");
  ed.setCursor(TextPosition(0, 1));
  ed.moveLineEnd();
  CHECK_POS(ed.cursor(), 0, 3);
  ed.moveRight();
  CHECK_POS(ed.cursor(), 1, 0);
  ed.moveLineEnd();
  CHECK_POS(ed.cursor(), 1, 3);
  ed.moveLineStart();
  CHECK_POS(ed.cursor(), 1, 0);
  ed.moveDocumentEnd();
  CHECK_POS(ed.cursor(), 1, 3);
  ed.moveDocumentStart();
  CHECK_POS(ed.cursor(), 0, 0);

  ed.setCursor(TextPosition(0, 1));
  ed.moveRight(true);
  CHECK(ed.hasSelection());
  CHECK_POS(ed.cursor(), 0, 2);
  CHECK_POS(ed.anchor(), 0, 1);
  CHECK_TEXT(ed.selectedText().c_str(), "b");
  ed.moveRight(true);
  CHECK_TEXT(ed.selectedText().c_str(), "bc");
  ed.moveLeft(false);
  CHECK(!ed.hasSelection());
  CHECK_POS(ed.cursor(), 0, 1);

  ed.setSelection(TextPosition(0, 2), TextPosition(0, 0));
  ed.moveRight(false);
  CHECK(!ed.hasSelection());
  CHECK_POS(ed.cursor(), 0, 2);

  ed.loadText("foo bar.baz");
  ed.setCursor(TextPosition(0, 0));
  ed.moveWordRight();
  CHECK_POS(ed.cursor(), 0, 3);
  ed.moveWordRight();
  CHECK_POS(ed.cursor(), 0, 7);
  ed.moveWordRight();
  CHECK_POS(ed.cursor(), 0, 8);
  ed.moveWordRight();
  CHECK_POS(ed.cursor(), 0, 11);
  ed.moveWordLeft();
  CHECK_POS(ed.cursor(), 0, 8);
  ed.moveWordLeft();
  CHECK_POS(ed.cursor(), 0, 7);
  ed.moveWordLeft();
  CHECK_POS(ed.cursor(), 0, 4);
  ed.moveWordLeft();
  CHECK_POS(ed.cursor(), 0, 0);

  ed.loadText("0\n1\n2\n3\n4\n5\n6\n7\n8\n9");
  ed.setCursor(TextPosition(5, 1));
  ed.movePageDown(3);
  CHECK_POS(ed.cursor(), 8, 1);
  ed.movePageDown(100);
  CHECK_POS(ed.cursor(), 9, 1);
  ed.movePageUp(2);
  CHECK_POS(ed.cursor(), 7, 1);
  ed.movePageUp(100);
  CHECK_POS(ed.cursor(), 0, 1);

  ed.setCursor(TextPosition(99, 99));
  CHECK_POS(ed.cursor(), 9, 1);
  ed.setCursor(TextPosition(-5, -5));
  CHECK_POS(ed.cursor(), 0, 0);
}

static int positionToOffset(const TextDocument &doc, const TextPosition &pos)
{
  int offset = 0;
  for (int i = 0; i < pos.line; ++i)
    offset += doc.lineLength(i) + 1;
  offset += pos.column;
  return offset;
}

static stringc slice(const stringc &text, int begin, int end)
{
  if (begin < 0)
    begin = 0;
  if (end < begin)
    end = begin;
  if (end > (int)text.size())
    end = (int)text.size();
  stringc result;
  for (int i = begin; i < end; ++i)
    result.append(text[(irr::u32)i]);
  return result;
}

static stringc replaceRange(const stringc &text, int begin, int end, const stringc &replacement)
{
  stringc result = slice(text, 0, begin);
  result.append(replacement);
  result.append(slice(text, end, (int)text.size()));
  return result;
}

static int countReferenceLines(const stringc &text)
{
  int lines = 1;
  for (irr::u32 i = 0; i < text.size(); ++i)
  {
    if (text[i] == '\n')
      ++lines;
  }
  return lines;
}

static unsigned int nextRandom(unsigned int &state)
{
  state = state * 1664525u + 1013904223u;
  return state;
}

static stringc randomText(unsigned int &rng)
{
  static const char alphabet[] = "abc \t\n";
  stringc result;
  unsigned int length = nextRandom(rng) % 6;
  for (unsigned int i = 0; i < length; ++i)
  {
    char c = alphabet[nextRandom(rng) % (sizeof(alphabet) - 1)];
    result.append(c);
  }
  return result;
}

static void testRandomDocumentModel()
{
  unsigned int rng = 12345;
  TextDocument doc;
  stringc reference;

  for (int step = 0; step < 600; ++step)
  {
    if (nextRandom(rng) % 100 < 60)
    {
      int line = (int)(nextRandom(rng) % (unsigned int)doc.lineCount());
      int column = (int)(nextRandom(rng) % (unsigned int)(doc.lineLength(line) + 1));
      TextPosition pos(line, column);
      stringc text = randomText(rng);
      int offset = positionToOffset(doc, pos);
      reference = replaceRange(reference, offset, offset, text);
      doc.insert(pos, text.c_str(), (int)text.size());
    }
    else
    {
      int line1 = (int)(nextRandom(rng) % (unsigned int)doc.lineCount());
      int col1 = (int)(nextRandom(rng) % (unsigned int)(doc.lineLength(line1) + 1));
      int line2 = (int)(nextRandom(rng) % (unsigned int)doc.lineCount());
      int col2 = (int)(nextRandom(rng) % (unsigned int)(doc.lineLength(line2) + 1));
      TextPosition start(line1, col1);
      TextPosition end(line2, col2);
      if (end < start)
      {
        TextPosition tmp = start;
        start = end;
        end = tmp;
      }
      int begin = positionToOffset(doc, start);
      int finish = positionToOffset(doc, end);
      reference = replaceRange(reference, begin, finish, stringc());
      doc.erase(start, end);
    }
    CHECK(doc.getText() == reference);
    CHECK(doc.lineCount() == countReferenceLines(reference));
    CHECK(positionToOffset(doc, doc.endPosition()) == (int)reference.size());
  }
}

static void testRandomUndoRedo()
{
  unsigned int rng = 98765;
  TextEditor ed;
  ed.loadText("seed");
  stringc initial = ed.document().getText();

  for (int step = 0; step < 400; ++step)
  {
    unsigned int choice = nextRandom(rng) % 14;
    if (choice == 0)
    {
      stringc text = randomText(rng);
      ed.typeText(text.c_str(), (int)text.size());
    }
    else if (choice == 1)
    {
      stringc text = randomText(rng);
      ed.insertText(text.c_str(), (int)text.size());
    }
    else if (choice == 2)
    {
      ed.insertNewline();
    }
    else if (choice == 3)
    {
      ed.deleteBackward();
    }
    else if (choice == 4)
    {
      ed.deleteForward();
    }
    else if (choice == 5)
    {
      ed.deleteWordBackward();
    }
    else if (choice == 6)
    {
      ed.deleteWordForward();
    }
    else if (choice == 7)
    {
      ed.undo();
    }
    else if (choice == 8)
    {
      ed.redo();
    }
    else if (choice == 9)
    {
      ed.moveLeft(nextRandom(rng) % 2 != 0);
    }
    else if (choice == 10)
    {
      ed.moveRight(nextRandom(rng) % 2 != 0);
    }
    else if (choice == 11)
    {
      ed.moveDown(nextRandom(rng) % 2 != 0);
    }
    else if (choice == 12)
    {
      ed.moveWordRight(nextRandom(rng) % 2 != 0);
    }
    else
    {
      ed.deleteSelection();
    }

    const TextDocument &doc = ed.document();
    CHECK(doc.isValid(ed.cursor()));
    CHECK(doc.isValid(ed.anchor()));
    CHECK(ed.cursor() == doc.clamp(ed.cursor()));
    CHECK(ed.anchor() == doc.clamp(ed.anchor()));
    CHECK(ed.selectionStart() <= ed.selectionEnd());
  }

  stringc snapshot = ed.document().getText();
  while (ed.canUndo())
    ed.undo();
  CHECK(ed.document().getText() == initial);
  while (ed.canRedo())
    ed.redo();
  CHECK(ed.document().getText() == snapshot);
  CHECK(!ed.canRedo());
}

static void testWordSelection()
{
  TextEditor ed;
  ed.loadText("foo bar baz");
  ed.selectWordAt(TextPosition(0, 5));
  CHECK(ed.hasSelection());
  CHECK_POS(ed.selectionStart(), 0, 4);
  CHECK_POS(ed.selectionEnd(), 0, 7);
  CHECK_TEXT(ed.selectedText().c_str(), "bar");
  ed.selectWordAt(TextPosition(0, 3));
  CHECK(!ed.hasSelection());
  CHECK_POS(ed.cursor(), 0, 3);
  ed.selectWordAt(TextPosition(0, 99));
  CHECK(ed.hasSelection());
  CHECK_TEXT(ed.selectedText().c_str(), "baz");
}

static void testFileUtils()
{
  CHECK_TEXT(fileNamePart("/tmp/example/main.lua").c_str(), "main.lua");
  CHECK_TEXT(fileNamePart("C:\\Users\\test\\main.lua").c_str(), "main.lua");
  CHECK_TEXT(fileNamePart("main.lua").c_str(), "main.lua");
  CHECK_TEXT(fileNamePart("/tmp/example/").c_str(), "");
  CHECK_TEXT(fileNamePart("").c_str(), "");
  CHECK_TEXT(fileNamePart(NULL).c_str(), "");

  CHECK_TEXT(directoryPart("/tmp/example/main.lua").c_str(), "/tmp/example");
  CHECK_TEXT(directoryPart("/main.lua").c_str(), "/");
  CHECK_TEXT(directoryPart("C:\\scripts\\main.lua").c_str(), "C:\\scripts");
  CHECK_TEXT(directoryPart("C:\\main.lua").c_str(), "C:\\");
  CHECK_TEXT(directoryPart("main.lua").c_str(), ".");
  CHECK_TEXT(directoryPart("").c_str(), "");
  CHECK_TEXT(directoryPart(NULL).c_str(), "");

  CHECK(isAbsolutePath("/tmp/main.lua"));
  CHECK(isAbsolutePath("C:\\main.lua"));
  CHECK(isAbsolutePath("C:/main.lua"));
  CHECK(isAbsolutePath("\\\\server\\share\\main.lua"));
  CHECK(!isAbsolutePath("main.lua"));
  CHECK(!isAbsolutePath("dir/main.lua"));
  CHECK(!isAbsolutePath("C:relative.lua"));
  CHECK(!isAbsolutePath(""));
  CHECK(!isAbsolutePath(NULL));

  CHECK(isLuaFile("script.lua"));
  CHECK(isLuaFile("/tmp/example/MAIN.LUA"));
  CHECK(isLuaFile("C:\\scripts\\test.Lua"));
  CHECK(isLuaFile(""));
  CHECK(isLuaFile(NULL));
  CHECK(!isLuaFile("readme.txt"));
  CHECK(!isLuaFile("script.luac"));
  CHECK(!isLuaFile("lua"));
  CHECK(!isLuaFile("dir.lua/file.txt"));

  CHECK_TEXT(resolvePath("main.lua", "/tmp/example").c_str(), "/tmp/example/main.lua");
  CHECK_TEXT(resolvePath("main.lua", "/tmp/example/").c_str(), "/tmp/example/main.lua");
  CHECK_TEXT(resolvePath("sub/main.lua", "/tmp/example").c_str(), "/tmp/example/sub/main.lua");
  CHECK_TEXT(resolvePath("main.lua", "/").c_str(), "/main.lua");
  CHECK_TEXT(resolvePath("main.lua", "C:\\work").c_str(), "C:\\work\\main.lua");
  CHECK_TEXT(resolvePath("/etc/hosts", "/tmp/example").c_str(), "/etc/hosts");
  CHECK_TEXT(resolvePath("C:\\main.lua", "/tmp/example").c_str(), "C:\\main.lua");
  CHECK_TEXT(resolvePath("main.lua", "").c_str(), "main.lua");
  CHECK_TEXT(resolvePath("", "/tmp/example").c_str(), "");
}

static void checkSpan(const LuaHighlighter &highlighter, int line, int index,
                      int start, int end, LuaTokenType type, int sourceLine)
{
  ++g_checks;
  const irr::core::array<LuaTokenSpan> &spans = highlighter.spansForLine(line);
  if (index < 0 || index >= (int)spans.size())
  {
    ++g_failures;
    printf("FAIL line %d: missing span %d on line %d (have %d)\n",
           sourceLine, index, line, (int)spans.size());
    return;
  }
  const LuaTokenSpan &span = spans[(irr::u32)index];
  if (span.start != start || span.end != end || span.type != type)
  {
    ++g_failures;
    printf("FAIL line %d: span %d on line %d: expected (%d,%d,%d), got (%d,%d,%d)\n",
           sourceLine, index, line, start, end, (int)type,
           span.start, span.end, (int)span.type);
  }
}

#define CHECK_SPAN(highlighter, line, index, start, end, type) \
  checkSpan((highlighter), (line), (index), (start), (end), (type), __LINE__)

static void testLuaHighlighter()
{
  {
    TextDocument doc;
    doc.loadText("local x = 42 -- comment\nprint(\"hi\")");
    LuaHighlighter highlighter;
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(0).size() == 3);
    CHECK_SPAN(highlighter, 0, 0, 0, 5, LUA_TOKEN_KEYWORD);
    CHECK_SPAN(highlighter, 0, 1, 10, 12, LUA_TOKEN_NUMBER);
    CHECK_SPAN(highlighter, 0, 2, 13, 23, LUA_TOKEN_COMMENT);
    CHECK((int)highlighter.spansForLine(1).size() == 1);
    CHECK_SPAN(highlighter, 1, 0, 6, 10, LUA_TOKEN_STRING);
    CHECK(highlighter.spansForLine(99).empty());
  }

  {
    TextDocument doc;
    doc.loadText(
        "local function end if then else elseif for while do repeat until "
        "return break and or not in nil true false self localx");
    LuaHighlighter highlighter;
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(0).size() == 21);
    CHECK_SPAN(highlighter, 0, 0, 0, 5, LUA_TOKEN_KEYWORD);
    CHECK_SPAN(highlighter, 0, 1, 6, 14, LUA_TOKEN_KEYWORD);
  }

  {
    TextDocument doc;
    doc.loadText("x = 42 0x1F 3.14 1e9 2.5e-3 .5");
    LuaHighlighter highlighter;
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(0).size() == 6);
    CHECK_SPAN(highlighter, 0, 0, 4, 6, LUA_TOKEN_NUMBER);
    CHECK_SPAN(highlighter, 0, 1, 7, 11, LUA_TOKEN_NUMBER);
    CHECK_SPAN(highlighter, 0, 2, 12, 16, LUA_TOKEN_NUMBER);
    CHECK_SPAN(highlighter, 0, 3, 17, 20, LUA_TOKEN_NUMBER);
    CHECK_SPAN(highlighter, 0, 4, 21, 27, LUA_TOKEN_NUMBER);
    CHECK_SPAN(highlighter, 0, 5, 28, 30, LUA_TOKEN_NUMBER);
  }

  {
    TextDocument doc;
    doc.loadText(
        "local s = \"a--b\" -- c\n"
        "local t = 'it\\'s' -- tail\n"
        "--[[ first\n"
        "second ]] local x = 5\n"
        "--[=[ block ]=] local y = 6\n"
        "local z = [==[a]]b]==] -- end");
    LuaHighlighter highlighter;
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(0).size() == 3);
    CHECK_SPAN(highlighter, 0, 0, 0, 5, LUA_TOKEN_KEYWORD);
    CHECK_SPAN(highlighter, 0, 1, 10, 16, LUA_TOKEN_STRING);
    CHECK_SPAN(highlighter, 0, 2, 17, 21, LUA_TOKEN_COMMENT);
    CHECK((int)highlighter.spansForLine(1).size() == 3);
    CHECK_SPAN(highlighter, 1, 1, 10, 17, LUA_TOKEN_STRING);
    CHECK_SPAN(highlighter, 1, 2, 18, 25, LUA_TOKEN_COMMENT);
    CHECK((int)highlighter.spansForLine(2).size() == 1);
    CHECK_SPAN(highlighter, 2, 0, 0, 10, LUA_TOKEN_COMMENT);
    CHECK((int)highlighter.spansForLine(3).size() == 3);
    CHECK_SPAN(highlighter, 3, 0, 0, 9, LUA_TOKEN_COMMENT);
    CHECK_SPAN(highlighter, 3, 1, 10, 15, LUA_TOKEN_KEYWORD);
    CHECK_SPAN(highlighter, 3, 2, 20, 21, LUA_TOKEN_NUMBER);
    CHECK((int)highlighter.spansForLine(4).size() == 3);
    CHECK_SPAN(highlighter, 4, 0, 0, 15, LUA_TOKEN_COMMENT);
    CHECK_SPAN(highlighter, 4, 1, 16, 21, LUA_TOKEN_KEYWORD);
    CHECK_SPAN(highlighter, 4, 2, 26, 27, LUA_TOKEN_NUMBER);
    CHECK((int)highlighter.spansForLine(5).size() == 3);
    CHECK_SPAN(highlighter, 5, 0, 0, 5, LUA_TOKEN_KEYWORD);
    CHECK_SPAN(highlighter, 5, 1, 10, 22, LUA_TOKEN_STRING);
    CHECK_SPAN(highlighter, 5, 2, 23, 29, LUA_TOKEN_COMMENT);
  }

  {
    TextDocument doc;
    doc.loadText(
        "local s = \"line\\\n"
        "continued\" -- ok\n"
        "local q = \"oops\n"
        "local r = 1");
    LuaHighlighter highlighter;
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(0).size() == 2);
    CHECK_SPAN(highlighter, 0, 1, 10, 16, LUA_TOKEN_STRING);
    CHECK((int)highlighter.spansForLine(1).size() == 2);
    CHECK_SPAN(highlighter, 1, 0, 0, 10, LUA_TOKEN_STRING);
    CHECK_SPAN(highlighter, 1, 1, 11, 16, LUA_TOKEN_COMMENT);
    CHECK((int)highlighter.spansForLine(2).size() == 2);
    CHECK_SPAN(highlighter, 2, 1, 10, 15, LUA_TOKEN_STRING);
    CHECK((int)highlighter.spansForLine(3).size() == 2);
    CHECK_SPAN(highlighter, 3, 0, 0, 5, LUA_TOKEN_KEYWORD);
    CHECK_SPAN(highlighter, 3, 1, 10, 11, LUA_TOKEN_NUMBER);
  }

  {
    TextDocument doc;
    doc.loadText("local x = 1");
    LuaHighlighter highlighter;
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(0).size() == 2);
    doc.insert(TextPosition(0, 11), "-- note");
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(0).size() == 3);
    CHECK_SPAN(highlighter, 0, 2, 11, 18, LUA_TOKEN_COMMENT);
    doc.insert(doc.endPosition(), "\n[[block");
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(1).size() == 1);
    CHECK_SPAN(highlighter, 1, 0, 0, 7, LUA_TOKEN_STRING);
    doc.clear();
    highlighter.update(doc);
    CHECK(highlighter.spansForLine(0).empty());
  }

  {
    TextDocument doc;
    doc.loadText("#!/usr/bin/env lua\nlocal x = 1");
    LuaHighlighter highlighter;
    highlighter.update(doc);
    CHECK((int)highlighter.spansForLine(0).size() == 1);
    CHECK_SPAN(highlighter, 0, 0, 0, 18, LUA_TOKEN_COMMENT);
  }
}

static void checkMatch(const TextMatch &match, int startLine, int startColumn,
                       int endLine, int endColumn, int sourceLine)
{
  ++g_checks;
  if (match.start.line != startLine || match.start.column != startColumn ||
      match.end.line != endLine || match.end.column != endColumn)
  {
    ++g_failures;
    printf("FAIL line %d: match expected (%d,%d)-(%d,%d), got (%d,%d)-(%d,%d)\n",
           sourceLine, startLine, startColumn, endLine, endColumn,
           match.start.line, match.start.column, match.end.line, match.end.column);
  }
}

#define CHECK_MATCH(match, startLine, startColumn, endLine, endColumn) \
  checkMatch((match), (startLine), (startColumn), (endLine), (endColumn), __LINE__)

static void testTextSearch()
{
  TextDocument doc;
  doc.loadText("foo bar foo\nFOO baz\nfoofoo\n");

  irr::core::array<TextMatch> matches;
  collectMatches(doc, "foo", false, matches);
  CHECK(matches.size() == 5);
  CHECK_MATCH(matches[0], 0, 0, 0, 3);
  CHECK_MATCH(matches[1], 0, 8, 0, 11);
  CHECK_MATCH(matches[2], 1, 0, 1, 3);
  CHECK_MATCH(matches[3], 2, 0, 2, 3);
  CHECK_MATCH(matches[4], 2, 3, 2, 6);

  collectMatches(doc, "foo", true, matches);
  CHECK(matches.size() == 4);
  CHECK_MATCH(matches[2], 2, 0, 2, 3);

  collectMatches(doc, "", false, matches);
  CHECK(matches.size() == 0);

  TextMatch match;
  CHECK(findNextMatch(doc, TextPosition(0, 4), "foo", true, match));
  CHECK_MATCH(match, 0, 8, 0, 11);
  CHECK(findNextMatch(doc, TextPosition(2, 0), "foo", false, match));
  CHECK_MATCH(match, 2, 0, 2, 3);
  CHECK(findNextMatch(doc, TextPosition(2, 6), "foo", true, match));
  CHECK_MATCH(match, 0, 0, 0, 3);
  CHECK(!findNextMatch(doc, TextPosition(0, 0), "missing", false, match));

  CHECK(findPreviousMatch(doc, TextPosition(0, 8), "foo", false, match));
  CHECK_MATCH(match, 0, 0, 0, 3);
  CHECK(findPreviousMatch(doc, TextPosition(0, 0), "foo", false, match));
  CHECK_MATCH(match, 2, 3, 2, 6);
  CHECK(findPreviousMatch(doc, TextPosition(1, 0), "foo", false, match));
  CHECK_MATCH(match, 0, 8, 0, 11);

  TextEditor ed;
  ed.loadText("one two one\nONE one");
  CHECK(ed.replaceAll("one", "1", false) == 4);
  CHECK_TEXT(ed.document().getText().c_str(), "1 two 1\n1 1");
  CHECK(ed.canUndo());
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "one two one\nONE one");
  ed.redo();
  CHECK_TEXT(ed.document().getText().c_str(), "1 two 1\n1 1");

  ed.loadText("one ONE one");
  CHECK(ed.replaceAll("one", "x", true) == 2);
  CHECK_TEXT(ed.document().getText().c_str(), "x ONE x");

  ed.loadText("a b a");
  CHECK(ed.replaceAll("a", "", false) == 2);
  CHECK_TEXT(ed.document().getText().c_str(), " b ");
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "a b a");

  ed.loadText("a a");
  CHECK(ed.replaceAll("a", "aa", false) == 2);
  CHECK_TEXT(ed.document().getText().c_str(), "aa aa");
  CHECK(ed.replaceAll("", "x", false) == 0);
  CHECK(ed.replaceAll("missing", "x", false) == 0);

  ed.loadText("a b\nc");
  CHECK(ed.replaceAll("a", "x\ny", false) == 1);
  CHECK_TEXT(ed.document().getText().c_str(), "x\ny b\nc");
  ed.undo();
  CHECK_TEXT(ed.document().getText().c_str(), "a b\nc");
}

static void testHelpDocument()
{
  HelpDocument doc;
  doc.parse(
      "# Title\n\n"
      "[Index](index.md) > [Screen](m0000001.md) > OpenScreen\n\n"
      "Use `OpenScreen` with [this link](f0000001.md).\n\n"
      "```\n"
      "void OpenScreen(int width)\n"
      "```\n");

  CHECK(doc.lineCount() == 9);
  CHECK_TEXT(doc.line(0).c_str(), "Title");
  CHECK_TEXT(doc.line(1).c_str(), "=====");
  CHECK_TEXT(doc.line(2).c_str(), "");
  CHECK_TEXT(doc.line(3).c_str(), "Index > Screen > OpenScreen");
  CHECK_TEXT(doc.line(5).c_str(), "Use OpenScreen with this link.");
  CHECK_TEXT(doc.line(7).c_str(), "void OpenScreen(int width)");

  const irr::core::array<HelpSpan> &breadcrumbSpans = doc.spansForLine(3);
  CHECK(breadcrumbSpans.size() == 2);
  CHECK(breadcrumbSpans[0].start == 0 && breadcrumbSpans[0].end == 5 &&
        breadcrumbSpans[0].style == HELP_STYLE_LINK);
  CHECK(breadcrumbSpans[1].start == 8 && breadcrumbSpans[1].end == 14 &&
        breadcrumbSpans[1].style == HELP_STYLE_LINK);

  const irr::core::array<HelpSpan> &inlineSpans = doc.spansForLine(5);
  CHECK(inlineSpans.size() == 2);
  CHECK(inlineSpans[0].start == 4 && inlineSpans[0].end == 14 &&
        inlineSpans[0].style == HELP_STYLE_CODE);
  CHECK(inlineSpans[1].start == 20 && inlineSpans[1].end == 29 &&
        inlineSpans[1].style == HELP_STYLE_LINK);

  const irr::core::array<HelpSpan> &codeSpans = doc.spansForLine(7);
  CHECK(codeSpans.size() == 1);
  CHECK(codeSpans[0].start == 0 && codeSpans[0].end == 26 &&
        codeSpans[0].style == HELP_STYLE_CODE);

  CHECK(doc.links().size() == 3);
  CHECK(doc.linkIndexAt(3, 1) == 0);
  CHECK(doc.linkIndexAt(3, 10) == 1);
  CHECK(doc.linkIndexAt(5, 22) == 2);
  CHECK(doc.linkIndexAt(5, 0) == -1);
  CHECK(doc.linkIndexAt(99, 0) == -1);
  irr::core::stringc target;
  CHECK(doc.linkAt(3, 1, target));
  CHECK_TEXT(target.c_str(), "index.md");
  CHECK(doc.linkAt(3, 10, target));
  CHECK_TEXT(target.c_str(), "m0000001.md");
  CHECK(doc.linkAt(5, 22, target));
  CHECK_TEXT(target.c_str(), "f0000001.md");
  CHECK(!doc.linkAt(5, 0, target));
  CHECK(!doc.linkAt(99, 0, target));
  CHECK(doc.line(99).size() == 0);
  CHECK(doc.spansForLine(99).size() == 0);
  CHECK_TEXT(doc.displayText().c_str(),
             "Title\n=====\n\nIndex > Screen > OpenScreen\n\n"
             "Use OpenScreen with this link.\n\n"
             "void OpenScreen(int width)\n");

  HelpDocument headings;
  headings.parse("# One\n\n## Two\n\n### Three\n\n#NotAHeading\n");
  CHECK(headings.lineCount() == 11);
  CHECK_TEXT(headings.line(0).c_str(), "One");
  CHECK_TEXT(headings.line(1).c_str(), "===");
  CHECK_TEXT(headings.line(2).c_str(), "");
  CHECK_TEXT(headings.line(3).c_str(), "Two");
  CHECK_TEXT(headings.line(4).c_str(), "---");
  CHECK_TEXT(headings.line(5).c_str(), "");
  CHECK_TEXT(headings.line(6).c_str(), "Three");
  CHECK_TEXT(headings.line(7).c_str(), "~~~~~");
  CHECK_TEXT(headings.line(9).c_str(), "#NotAHeading");

  HelpSymbolTable symbols;
  symbols.parse(
      "OpenScreen\tvoid OpenScreen(int width, int height, int depth, int flags)\tf0000304.md\r\n"
      "SCREEN_FULLSCREEN\tSCREEN_FULLSCREEN = 1\tm0000025.md\n");
  const HelpSymbol *symbol = symbols.find("OpenScreen");
  CHECK(symbol != NULL);
  if (symbol)
  {
    CHECK_TEXT(symbol->signature.c_str(),
               "void OpenScreen(int width, int height, int depth, int flags)");
    CHECK_TEXT(symbol->page.c_str(), "f0000304.md");
  }
  symbol = symbols.find("SCREEN_FULLSCREEN");
  CHECK(symbol != NULL);
  if (symbol)
    CHECK_TEXT(symbol->signature.c_str(), "SCREEN_FULLSCREEN = 1");
  CHECK(symbols.find("Missing") == NULL);
  CHECK(symbols.find(NULL) == NULL);
  irr::core::array<stringc> symbolNames;
  symbols.appendNames(symbolNames);
  CHECK(symbolNames.size() == 2);
  CHECK_TEXT(symbolNames[0].c_str(), "OpenScreen");
  CHECK_TEXT(symbolNames[1].c_str(), "SCREEN_FULLSCREEN");

  irr::core::stringc identifier;
  CHECK(findIdentifierAt("call OpenScreen()", 7, identifier));
  CHECK_TEXT(identifier.c_str(), "OpenScreen");
  CHECK(findIdentifierAt("call OpenScreen()", 15, identifier));
  CHECK_TEXT(identifier.c_str(), "OpenScreen");
  CHECK(!findIdentifierAt("call OpenScreen()", 16, identifier));
  CHECK(!findIdentifierAt("   ", 1, identifier));
  CHECK(findIdentifierAt("x foo_1 y", 4, identifier));
  CHECK_TEXT(identifier.c_str(), "foo_1");
}

static void testClearAndLoad()
{
  TextEditor ed;
  ed.loadText("one\r\ntwo");
  CHECK(ed.document().lineEnding() == LINE_ENDING_CRLF);
  CHECK(!ed.isDirty());
  CHECK(!ed.canUndo());
  CHECK(!ed.canRedo());
  CHECK_POS(ed.cursor(), 0, 0);
  CHECK_POS(ed.anchor(), 0, 0);

  ed.typeText("X");
  CHECK(ed.isDirty());
  ed.clear();
  CHECK(!ed.isDirty());
  CHECK(!ed.canUndo());
  CHECK_TEXT(ed.document().getText().c_str(), "");
  CHECK(ed.document().lineEnding() == LINE_ENDING_LF);
  CHECK_POS(ed.cursor(), 0, 0);
}

static bool writeTestFile(const stringc &path, const char *content)
{
  FILE *file = fopen(path.c_str(), "wb");
  if (!file)
    return false;
  if (content)
    fwrite(content, 1, strlen(content), file);
  fclose(file);
  return true;
}

static void makeTestDirs(const stringc &path)
{
  stringc current;
  for (irr::u32 i = 0; i < path.size(); ++i)
  {
    char c = path[i];
    if (c == '/' || c == '\\')
    {
      if (current.size() > 0)
        TEST_MKDIR(current.c_str());
    }
    current.append(c);
  }
  if (current.size() > 0)
    TEST_MKDIR(current.c_str());
}

static const ScriptSymbol *findScriptSymbol(const irr::core::array<ScriptSymbol> &symbols,
                                            const char *name)
{
  for (irr::u32 i = 0; i < symbols.size(); ++i)
  {
    if (symbols[i].name == name)
      return &symbols[i];
  }
  return NULL;
}

static bool containsCompletionName(const irr::core::array<stringc> &names, const char *name)
{
  for (irr::u32 i = 0; i < names.size(); ++i)
  {
    if (names[i] == name)
      return true;
  }
  return false;
}

static void testLuaSymbols()
{
  const char *source =
      "local x = 1\n"
      "function foo(a, b)\n"
      "  local inner = a\n"
      "  for i = 1, 10 do\n"
      "    print(i)\n"
      "  end\n"
      "end\n"
      "bar = 5\n"
      "local baz = function(c)\n"
      "  return c\n"
      "end\n"
      "function M.helper(d)\n"
      "end\n"
      "for k, v in pairs(t) do\n"
      "end\n"
      "local function helper()\n"
      "end\n"
      "-- local nope = 1\n"
      "--[[ block comment ]]\n"
      "if true then\n"
      "  local scoped = 1\n"
      "end\n";
  irr::core::array<ScriptSymbol> symbols;
  scanLuaSymbols(source, symbols);

  const ScriptSymbol *sym = findScriptSymbol(symbols, "x");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 1);
  sym = findScriptSymbol(symbols, "foo");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_FUNCTION && sym->line == 2);
  sym = findScriptSymbol(symbols, "a");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 2);
  sym = findScriptSymbol(symbols, "b");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 2);
  sym = findScriptSymbol(symbols, "inner");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 3);
  sym = findScriptSymbol(symbols, "i");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 4);
  sym = findScriptSymbol(symbols, "bar");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_GLOBAL && sym->line == 8);
  sym = findScriptSymbol(symbols, "baz");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 9);
  sym = findScriptSymbol(symbols, "c");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 9);
  sym = findScriptSymbol(symbols, "M.helper");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_FUNCTION && sym->line == 12);
  sym = findScriptSymbol(symbols, "d");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 12);
  sym = findScriptSymbol(symbols, "k");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 14);
  sym = findScriptSymbol(symbols, "v");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 14);
  sym = findScriptSymbol(symbols, "helper");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 16);
  sym = findScriptSymbol(symbols, "scoped");
  CHECK(sym != NULL && sym->kind == SCRIPT_SYMBOL_LOCAL && sym->line == 21);
  CHECK(findScriptSymbol(symbols, "nope") == NULL);
  CHECK(findScriptSymbol(symbols, "print") == NULL);

  irr::core::array<stringc> globals;
  appendScriptSymbolNames(symbols, true, globals);
  CHECK(containsCompletionName(globals, "foo"));
  CHECK(containsCompletionName(globals, "bar"));
  CHECK(!containsCompletionName(globals, "baz"));
  CHECK(!containsCompletionName(globals, "x"));
  CHECK(!containsCompletionName(globals, "M.helper"));

  irr::core::array<stringc> allNames;
  appendScriptSymbolNames(symbols, false, allNames);
  CHECK(containsCompletionName(allNames, "baz"));
  CHECK(containsCompletionName(allNames, "x"));
  CHECK(!containsCompletionName(allNames, "M.helper"));
}

static void testLuaCompletionNames()
{
  irr::core::array<stringc> names;
  names.push_back("beta");
  names.push_back("Alpha");
  names.push_back("alpha");
  names.push_back("BETA");
  names.push_back("gamma");
  sortUniqueCompletionNames(names);
  CHECK(names.size() == 3);
  if (names.size() == 3)
  {
    CHECK_TEXT(names[0].c_str(), "Alpha");
    CHECK_TEXT(names[1].c_str(), "BETA");
    CHECK_TEXT(names[2].c_str(), "gamma");
  }

  names.clear();
  names.push_back("foo");
  names.push_back("foobar");
  names.push_back("bar");
  names.push_back("Beta");
  names.push_back("baz");
  names.push_back("Alpha");
  sortUniqueCompletionNames(names);
  CHECK(names.size() == 6);
  if (names.size() == 6)
  {
    CHECK_TEXT(names[0].c_str(), "Alpha");
    CHECK_TEXT(names[1].c_str(), "bar");
    CHECK_TEXT(names[2].c_str(), "baz");
    CHECK_TEXT(names[3].c_str(), "Beta");
    CHECK_TEXT(names[4].c_str(), "foo");
    CHECK_TEXT(names[5].c_str(), "foobar");
  }

  irr::core::array<stringc> results;
  CHECK(filterCompletionNames(names, "ba", results, 0) == 2);
  CHECK(results.size() == 2);
  if (results.size() == 2)
  {
    CHECK_TEXT(results[0].c_str(), "bar");
    CHECK_TEXT(results[1].c_str(), "baz");
  }
  CHECK(filterCompletionNames(names, "B", results, 0) == 3);
  if (results.size() == 3)
  {
    CHECK_TEXT(results[0].c_str(), "bar");
    CHECK_TEXT(results[1].c_str(), "baz");
    CHECK_TEXT(results[2].c_str(), "Beta");
  }
  CHECK(filterCompletionNames(names, "FOO", results, 0) == 2);
  CHECK(filterCompletionNames(names, "ba", results, 1) == 1);
  if (results.size() == 1)
    CHECK_TEXT(results[0].c_str(), "bar");
  CHECK(filterCompletionNames(names, "zzz", results, 0) == 0);
  CHECK(results.size() == 0);
  CHECK(filterCompletionNames(names, "", results, 0) == 6);

  irr::core::array<stringc> builtins;
  appendLuaBuiltinNames(builtins);
  sortUniqueCompletionNames(builtins);
  CHECK(containsCompletionName(builtins, "import"));
  CHECK(containsCompletionName(builtins, "load"));
  CHECK(containsCompletionName(builtins, "function"));
  CHECK(containsCompletionName(builtins, "print"));
  CHECK(containsCompletionName(builtins, "math"));
  CHECK(containsCompletionName(builtins, "table"));
}

static void testCompletionProjectScan()
{
  char baseBuffer[64];
  sprintf(baseBuffer, "editor_completion_test_%d", (int)TEST_PROCESS_ID());
  const stringc base(baseBuffer);
  const stringc withRoot = base + "/withroot";
  const stringc nested = base + "/nested";
  const stringc orphan = base + "/orphan";

  makeTestDirs(withRoot + "/scripts");
  makeTestDirs(withRoot + "/.hidden");
  makeTestDirs(withRoot + "/build.build");
  makeTestDirs(nested + "/inner/deep");
  makeTestDirs(orphan + "/scripts");

  CHECK(writeTestFile(withRoot + "/main.lua",
                      "function projectGlobal()\nend\nlocal hidden = 1\nshared = 2\n"));
  CHECK(writeTestFile(withRoot + "/scripts/a.lua",
                      "function scriptFunc()\nend\nlocal scriptLocal = 1\nGLOBAL_X = 3\n"));
  CHECK(writeTestFile(withRoot + "/.hidden/secret.lua",
                      "function hiddenFunc()\nend\n"));
  CHECK(writeTestFile(withRoot + "/build.build/out.lua",
                      "function buildFunc()\nend\n"));
  CHECK(writeTestFile(withRoot + "/scripts/note.txt",
                      "function txtFunc()\nend\n"));
  CHECK(writeTestFile(nested + "/main.lua",
                      "function outerGlobal()\nend\n"));
  CHECK(writeTestFile(nested + "/inner/main.lua",
                      "function innerGlobal()\nend\n"));
  CHECK(writeTestFile(nested + "/inner/deep/x.lua",
                      "function deepGlobal()\nend\n"));
  CHECK(writeTestFile(orphan + "/scripts/b.lua",
                      "function orphanFunc()\nend\n"));

  stringc root;
  CHECK(findProjectRoot(withRoot + "/scripts/a.lua", root));
  CHECK_TEXT(root.c_str(), withRoot.c_str());
  CHECK(findProjectRoot(withRoot + "/main.lua", root));
  CHECK_TEXT(root.c_str(), withRoot.c_str());
  CHECK(findProjectRoot(nested + "/inner/deep/x.lua", root));
  CHECK_TEXT(root.c_str(), (nested + "/inner").c_str());
  CHECK(findProjectRoot(nested + "/other.lua", root));
  CHECK_TEXT(root.c_str(), nested.c_str());
  CHECK(!findProjectRoot(orphan + "/scripts/b.lua", root));
  CHECK(!findProjectRoot("", root));

  irr::core::array<OpenScriptBuffer> buffers;
  buffers.push_back(OpenScriptBuffer(withRoot + "/scripts/a.lua",
                                     "function openBufGlobal()\nend\nlocal fromOpen = 1\n"));
  buffers.push_back(OpenScriptBuffer(withRoot + "/scripts/new.lua",
                                     "function unsavedGlobal()\nend\n"));

  irr::core::array<stringc> names;
  collectProjectSymbolNames(withRoot, buffers, names);
  CHECK(names.size() == 4);
  if (names.size() == 4)
  {
    CHECK_TEXT(names[0].c_str(), "openBufGlobal");
    CHECK_TEXT(names[1].c_str(), "projectGlobal");
    CHECK_TEXT(names[2].c_str(), "shared");
    CHECK_TEXT(names[3].c_str(), "unsavedGlobal");
  }
  CHECK(!containsCompletionName(names, "scriptFunc"));
  CHECK(!containsCompletionName(names, "hiddenFunc"));
  CHECK(!containsCompletionName(names, "buildFunc"));
  CHECK(!containsCompletionName(names, "txtFunc"));
  CHECK(!containsCompletionName(names, "hidden"));
  CHECK(!containsCompletionName(names, "fromOpen"));

  collectProjectSymbolNames(nested + "/inner", buffers, names);
  CHECK(names.size() == 2);
  if (names.size() == 2)
  {
    CHECK_TEXT(names[0].c_str(), "deepGlobal");
    CHECK_TEXT(names[1].c_str(), "innerGlobal");
  }

  collectProjectSymbolNames("", buffers, names);
  CHECK(names.size() == 0);

  remove((withRoot + "/main.lua").c_str());
  remove((withRoot + "/scripts/a.lua").c_str());
  remove((withRoot + "/.hidden/secret.lua").c_str());
  remove((withRoot + "/build.build/out.lua").c_str());
  remove((withRoot + "/scripts/note.txt").c_str());
  remove((nested + "/main.lua").c_str());
  remove((nested + "/inner/main.lua").c_str());
  remove((nested + "/inner/deep/x.lua").c_str());
  remove((orphan + "/scripts/b.lua").c_str());
  TEST_RMDIR((withRoot + "/scripts").c_str());
  TEST_RMDIR((withRoot + "/.hidden").c_str());
  TEST_RMDIR((withRoot + "/build.build").c_str());
  TEST_RMDIR(withRoot.c_str());
  TEST_RMDIR((nested + "/inner/deep").c_str());
  TEST_RMDIR((nested + "/inner").c_str());
  TEST_RMDIR(nested.c_str());
  TEST_RMDIR((orphan + "/scripts").c_str());
  TEST_RMDIR(orphan.c_str());
  TEST_RMDIR(base.c_str());
}

static void testProjectPackagePaths()
{
  const irr::core::stringc extension = platformPackageExtension();
#if defined(_WIN32)
  CHECK_TEXT(extension.c_str(), ".exe");
#elif defined(__APPLE__) && defined(__MACH__)
  CHECK_TEXT(extension.c_str(), ".app");
#else
  CHECK_TEXT(extension.c_str(), "");
#endif

  const irr::core::stringc defaultPath = defaultPackagePath("/tmp/game");
  CHECK_TEXT(defaultPath.c_str(), (irr::core::stringc("/tmp/game/game") + extension).c_str());
  CHECK_TEXT(defaultPackagePath("/tmp/game/").c_str(),
             (irr::core::stringc("/tmp/game/game") + extension).c_str());

  const irr::core::stringc windowsPath = defaultPackagePath("C:\\work\\game");
  CHECK_TEXT(windowsPath.c_str(),
             (irr::core::stringc("C:\\work\\game\\game") + extension).c_str());

  const irr::core::stringc withoutExtension = ensurePackageExtension("/tmp/output");
  CHECK_TEXT(withoutExtension.c_str(), (irr::core::stringc("/tmp/output") + extension).c_str());
  const irr::core::stringc withExtension = ensurePackageExtension(withoutExtension);
  CHECK_TEXT(withExtension.c_str(), withoutExtension.c_str());
  if (extension.size() > 0)
  {
    irr::core::stringc upperExtension = extension;
    upperExtension.make_upper();
    const irr::core::stringc upperPath = ensurePackageExtension(
        irr::core::stringc("/tmp/output") + upperExtension);
    CHECK_TEXT(upperPath.c_str(), (irr::core::stringc("/tmp/output") + upperExtension).c_str());
  }
}

static void testDisplayConfig()
{
  DisplayConfig config = resolveDisplayConfig(0, 0, true, 1920, 1080);
  CHECK(config.width == 1920);
  CHECK(config.height == 1080);
  CHECK(!config.maximize);

  config = resolveDisplayConfig(0, 0, false, 1920, 1080);
  CHECK(config.width == 640);
  CHECK(config.height == 480);
  CHECK(config.maximize);

  config = resolveDisplayConfig(800, 600, false, 1920, 1080);
  CHECK(config.width == 800);
  CHECK(config.height == 600);
  CHECK(!config.maximize);

  config = resolveDisplayConfig(800, 600, true, 1920, 1080);
  CHECK(config.width == 800);
  CHECK(config.height == 600);
  CHECK(!config.maximize);

  config = resolveDisplayConfig(0, 600, true, 1920, 1080);
  CHECK(config.width == 1920);
  CHECK(config.height == 600);
  CHECK(!config.maximize);

  config = resolveDisplayConfig(0, 600, false, 1920, 1080);
  CHECK(config.width == 640);
  CHECK(config.height == 600);
  CHECK(!config.maximize);

  config = resolveDisplayConfig(-1, -1, false, 1920, 1080);
  CHECK(config.width == 640);
  CHECK(config.height == 480);
  CHECK(!config.maximize);
}

int main()
{
  testDocumentBasics();
  testDocumentLineEndings();
  testVisualColumns();
  testEditorTypingAndUndo();
  testDirtyState();
  testSelectionAndGroupedEdits();
  testDeleteRuns();
  testNavigation();
  testRandomDocumentModel();
  testRandomUndoRedo();
  testWordSelection();
  testFileUtils();
  testLuaHighlighter();
  testTextSearch();
  testHelpDocument();
  testLuaSymbols();
  testLuaCompletionNames();
  testCompletionProjectScan();
  testProjectPackagePaths();
  testDisplayConfig();
  testClearAndLoad();

  if (g_failures > 0)
  {
    printf("%d of %d checks failed\n", g_failures, g_checks);
    return 1;
  }
  printf("All %d checks passed\n", g_checks);
  return 0;
}
