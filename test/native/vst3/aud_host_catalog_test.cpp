// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

// The catalog with the modules of test/vst3, each read by the helper.

#include <atomic>
#include <fstream>
#include <future>

#include "aud_host_catalog_win.hpp"
#include "aud_host_scan.hpp"
#include "aud_host_text.hpp"
#include "aud_host_vst3_places.hpp"
#include "aud_test.hpp"
#include "fake_unit.hpp"

using namespace aud_host;
using namespace aud_test;

namespace {

// Counts the news of the catalog for as long as it lives.
struct Heard {
  std::atomic<int> ready{0};
  std::atomic<int> changed{0};
  Heard() {
    Catalog::get().listen([this](CatalogNews news) {
      (news == CatalogNews::ready ? ready : changed).fetch_add(1);
    });
  }
  ~Heard() { Catalog::get().listen(nullptr); }
};

bool waitReady(double seconds = 60) {
  return eventually([] { return Catalog::get().ready(); }, seconds);
}

std::vector<std::string> names() {
  std::vector<std::string> all;
  for (const Installed& one : Catalog::get().list()) {
    all.push_back(one.plugin.name);
  }
  return all;
}

std::string textOf(const fs::path& file) {
  std::string all;
  for (const std::string& line : readLines(file)) all += line + "\n";
  return all;
}

using Names = std::vector<std::string>;

}  // namespace

// ############################################################################

AUD_TEST(the_catalog_lists_the_instruments_of_a_folder) {
  Heard heard;
  useGoodModules();
  AUD_CHECK(waitReady());
  AUD_CHECK(eventually([&] { return heard.ready == 1; }));
  AUD_CHECK(heard.changed == 0);
  const auto list = Catalog::get().list();
  // Neither the controller nor the effect.
  AUD_CHECK((names() == Names{"Test Unit", "Test Mono"}));
  if (list.size() != 2) return;
  AUD_CHECK(list[0].plugin.id == kUnitId);
  AUD_CHECK(list[0].plugin.maker == "audaudio");
  AUD_CHECK(list[0].plugin.version == "1.2.3");
  AUD_CHECK(list[1].plugin.id == kMonoId);
  AUD_CHECK(fs::is_regular_file(list[0].library));
}

AUD_TEST(the_catalog_keeps_what_it_read) {
  Scratch scratch("cache");
  const fs::path cache = scratch.path() / "deep" / "vst3.txt";
  const Catalog::Places places{{modules() / "good", modules() / "broken"},
                               cache};
  readNs = 5'000'000'000;
  Catalog::get().setPlaces(places);
  AUD_CHECK(waitReady());
  AUD_CHECK((names() == Names{"Test Unit", "Test Mono"}));
  const std::string kept = textOf(cache);
  for (const char* broken : {"Crash.vst3", "Hang.vst3", "Text.vst3"}) {
    AUD_CHECK(kept.find(broken) != std::string::npos);
  }
  AUD_CHECK(kept.find("unreadable") != std::string::npos);

  // Another start reads the file and opens nothing: the one that hangs would
  // take its time.
  const int64_t before = nowNs();
  Catalog::get().setPlaces(places);
  AUD_CHECK(waitReady());
  AUD_CHECK(nowNs() - before < 4'000'000'000);
  AUD_CHECK((names() == Names{"Test Unit", "Test Mono"}));
  AUD_CHECK(textOf(cache) == kept);
  readNs = 60'000'000'000;
}

AUD_TEST(a_module_that_hangs_holds_up_neither_the_list_nor_the_others) {
  readNs = 7'000'000'000;
  patienceNs = 3'000'000'000;
  const int64_t before = nowNs();
  Catalog::get().setPlaces(
      Catalog::Places{{modules() / "broken", modules() / "good"}, {}});
  AUD_CHECK(waitReady());
  AUD_CHECK(nowNs() - before < 6'500'000'000);
  AUD_CHECK((names() == Names{"Test Unit", "Test Mono"}));
  // A plugin that is installed is found while the look still goes on, one
  // that is not only after it.
  std::promise<bool> found;
  std::promise<bool> missing;
  Catalog::get().find(
      kMonoId, [&](auto where) { found.set_value(where.has_value()); });
  Catalog::get().find(
      "nothing", [&](auto where) { missing.set_value(where.has_value()); });
  AUD_CHECK(found.get_future().get());
  AUD_CHECK(nowNs() - before < 6'500'000'000);
  AUD_CHECK(!missing.get_future().get());
  AUD_CHECK(nowNs() - before > 6'900'000'000);
  readNs = 60'000'000'000;
  patienceNs = kPatienceNs;
}

AUD_TEST(the_catalog_hears_of_a_plugin_that_comes_and_goes) {
  Scratch scratch("folder");
  const fs::path folder = scratch.path() / "VST3";
  Heard heard;
  Catalog::get().setPlaces(Catalog::Places{{folder}, {}});
  AUD_CHECK(waitReady());
  AUD_CHECK(names().empty());
  // The folder itself is not there yet; the catalog looks for it now and then.
  fs::create_directories(folder);
  fs::copy(modules() / "good" / "audaudio", folder / "audaudio",
           fs::copy_options::recursive);
  AUD_CHECK(eventually([] { return names().size() == 2; }, 15));
  AUD_CHECK(eventually([&] { return heard.changed == 1; }));
  fs::remove_all(folder / "audaudio");
  AUD_CHECK(eventually([] { return names().empty(); }, 10));
  AUD_CHECK(eventually([&] { return heard.changed == 2; }));
  useGoodModules();
  AUD_CHECK(waitReady());
}

AUD_TEST(a_module_that_fails_once_is_read_again) {
  Scratch scratch("again");
  fs::copy(modules() / "good", scratch.path(), fs::copy_options::recursive);
  const fs::path name = "Test Unit.vst3";
  fs::path mark = scratch.path() / "audaudio" / name / "Contents" /
                  "x86_64-win" / name;
  mark += ".fail";
  std::ofstream(mark) << "once";
  Catalog::get().setPlaces(Catalog::Places{{scratch.path()}, {}});
  AUD_CHECK(waitReady());
  AUD_CHECK(!fs::exists(mark));
  AUD_CHECK(names().size() == 2);
  useGoodModules();
  AUD_CHECK(waitReady());
}

AUD_TEST(the_catalog_looks_again_when_asked) {
  Heard heard;
  useGoodModules();
  AUD_CHECK(waitReady());
  Catalog::get().look();
  AUD_CHECK(waitReady());
  AUD_CHECK(eventually([&] { return heard.ready == 2; }));
  AUD_CHECK(heard.changed == 0);
  AUD_CHECK(names().size() == 2);
}

AUD_TEST(the_first_of_two_modules_with_one_plugin_counts) {
  Scratch scratch("twice");
  fs::copy(modules() / "good", scratch.path() / "a",
           fs::copy_options::recursive);
  Catalog::get().setPlaces(
      Catalog::Places{{scratch.path() / "a", modules() / "good"}, {}});
  AUD_CHECK(waitReady());
  const auto list = Catalog::get().list();
  AUD_CHECK(list.size() == 2);
  AUD_CHECK(!list.empty() &&
            list[0].library.native().starts_with(scratch.path().native()));
  useGoodModules();
  AUD_CHECK(waitReady());
}

// ############################################################################

AUD_TEST(a_cache_that_is_damaged_is_read_as_far_as_it_goes) {
  Scratch scratch("damaged");
  const fs::path cache = scratch.path() / "vst3.txt";
  for (const char* text :
       {"", "something else\n", "aud_audio_host 1\nclass\tA\tB\tC\tD\n",
        "aud_audio_host 1\nmodule\t\nmodule\tC:\\x\t1:2\n\t\t\t\n"}) {
    std::ofstream(cache, std::ios::binary) << text;
    Catalog::get().setPlaces(Catalog::Places{{modules() / "good"}, cache});
    AUD_CHECK(waitReady());
    AUD_CHECK(names().size() == 2);
  }
  useGoodModules();
  AUD_CHECK(waitReady());
}

AUD_TEST(a_line_carries_every_name) {
  const PluginClass odd{"1", "Pad\tGröße\n\"", "", "\\"};
  const auto back = classOf(classLine(odd));
  AUD_CHECK(back.has_value());
  AUD_CHECK(back && back->name == "Pad Größe \"");
  AUD_CHECK(back && back->maker.empty() && back->version == "\\");
  AUD_CHECK(!classOf("module\ta\tb\tc\td"));
  AUD_CHECK(!classOf("class\ta"));
}

AUD_TEST(text_is_cleaned_on_its_way) {
  AUD_CHECK(utf8(L"Gr\u00f6\u00dfe") == "Gr\xc3\xb6\xc3\x9f" "e");
  // Half a character.
  const char16_t half[] = {u'a', 0xD83C, 0};
  AUD_CHECK(fieldText(half, 3) == "a\xef\xbf\xbd");
  // A field that is full has no zero, and one may be in the code page of
  // Windows.
  const char full[] = {'a', 'b', 'c'};
  AUD_CHECK(fieldText(full, 2) == "ab");
  AUD_CHECK(fieldText("\xe4", 2) == utf8(wide(fieldText("\xe4", 2))));
  AUD_CHECK(!fieldText("\xe4", 2).empty());
  AUD_CHECK(json("a\"b\\c\n") == "\"a\\\"b\\\\c\\u000a\"");
  AUD_CHECK(json(0.5) == "0.5");
  AUD_CHECK(json(std::nan("")) == "0");
}

AUD_TEST(an_id_is_32_hexadecimal_digits) {
  Steinberg::TUID id;
  AUD_CHECK(classIdOf(kUnitId, id));
  AUD_CHECK(idOf(id) == kUnitId);
  for (const char* wrong : {"", "4155", "aumu:test:AudT",
                            "4155445445535431000000000000000X"}) {
    AUD_CHECK(!classIdOf(wrong, id));
  }
}
