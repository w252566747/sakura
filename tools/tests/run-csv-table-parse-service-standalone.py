#!/usr/bin/env python3
"""Exercise worker reparsing from an immutable CSV snapshot."""
from pathlib import Path
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]


def main() -> None:
    with tempfile.TemporaryDirectory(prefix="sakura-csv-parse-service-") as temp:
        temp_path = Path(temp)
        (temp_path / "StdAfx.h").write_text("#pragma once\n", encoding="utf-8")
        source = temp_path / "main.cpp"
        executable = temp_path / "csv-parse-service-test"
        source.write_text(r'''#include "parse/CSVTableParseService.h"
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <mutex>

int main() {
  using namespace csvtable;
  const std::wstring original = L"left,right\r\none,two\r\n";
  std::mutex mutex;
  std::condition_variable ready;
  std::optional<TableParseResult> result;
  auto receive = [&](TableParseResult value) {
    {
      std::lock_guard<std::mutex> lock(mutex);
      result = std::move(value);
    }
    ready.notify_one();
  };
  auto waitForResult = [&]() {
    std::unique_lock<std::mutex> lock(mutex);
    const bool completed = ready.wait_for(lock, std::chrono::seconds(5), [&] { return result.has_value(); });
    assert(completed);
    auto value = std::move(*result);
    result.reset();
    return value;
  };

  CSVTableParseService service(std::chrono::milliseconds(0));
  ParseOptions comma;
  comma.delimiter = L',';
  service.Schedule(41, 9, original, comma, receive, true);
  TableParseResult initial = waitForResult();
  assert(!initial.failed && initial.snapshot);
  assert(initial.documentId == 41 && initial.documentVersion == 9);
  assert(initial.snapshot->Text() == original);
  assert(initial.snapshot->Parsed().maxFieldCount == 2);

  ParseOptions tab;
  tab.delimiter = L'\t';
  service.ScheduleFromSnapshot(41, 9, initial.snapshot, tab, receive, true);
  TableParseResult reparsed = waitForResult();
  assert(!reparsed.failed && reparsed.snapshot);
  assert(reparsed.documentId == 41 && reparsed.documentVersion == 9);
  assert(reparsed.snapshot->Text() == original);
  assert(reparsed.snapshot->Options().delimiter == L'\t');
  assert(reparsed.snapshot->Parsed().maxFieldCount == 1);

  TextEditPatch patch{12, 3, L"ONE", true};
  service.SchedulePatchedFromSnapshot(41, 10, initial.snapshot, patch, comma, receive, true);
  TableParseResult patched = waitForResult();
  assert(!patched.failed && patched.snapshot);
  assert(patched.documentVersion == 10);
  assert(patched.snapshot->Text() == L"left,right\r\nONE,two\r\n");
  assert(patched.snapshot->Parsed().records.size() == 2);

  ParseOptions autoComma;
  autoComma.autoDetectDelimiter = true;
  service.Schedule(41, 11, L"a,b\r\n1,2\r\n", autoComma, receive, true);
  TableParseResult autoSource = waitForResult();
  assert(!autoSource.failed && autoSource.snapshot && autoSource.snapshot->Options().delimiter == L',');
  TextEditPatch fastPatch{7, 1, L"22", true};
  service.SchedulePatchedFromSnapshot(41, 12, autoSource.snapshot, fastPatch, autoComma, receive, true);
  TableParseResult fastPatched = waitForResult();
  assert(!fastPatched.failed && fastPatched.snapshot);
  assert(fastPatched.snapshot->Text() == L"a,b\r\n1,22\r\n");
  assert(fastPatched.snapshot->Parsed().records.size() == 2);

  ParseOptions automatic;
  automatic.autoDetectDelimiter = true;
  service.Schedule(41, 13, L"a\tb\r\n1\t2\r\n", automatic, receive, true);
  TableParseResult detected = waitForResult();
  assert(!detected.failed && detected.snapshot);
  assert(detected.snapshot->Options().delimiter == L'\t');
  assert(detected.snapshot->Parsed().maxFieldCount == 2);
  std::cout << "CSV parse worker supports patched cell edits and background delimiter detection\n";
}
''', encoding="utf-8")
        subprocess.run([
            "clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
            "-fsanitize=undefined", "-I", str(temp_path), "-I", str(ROOT / "sakura_core"),
            str(ROOT / "sakura_core/parse/CSVParser.cpp"),
            str(ROOT / "sakura_core/parse/CSVTableModel.cpp"),
            str(ROOT / "sakura_core/parse/CSVTableParseService.cpp"), str(source),
            "-pthread", "-o", str(executable),
        ], check=True)
        subprocess.run([str(executable)], check=True)


if __name__ == "__main__":
    main()
