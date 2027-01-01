// @license
// Copyright (c) Audanika. All Rights Reserved.
//
// Use of this source code is governed by terms that can be
// found in the LICENSE file in the root of this package.

#include "aud_host_core.hpp"

#include <thread>

#include "aud_host_workgroup.hpp"
#include "aud_test.hpp"
#include "fake_unit.hpp"

using namespace aud_host;

namespace {

constexpr int64_t kMs = 1'000'000;

struct Rig {
  std::shared_ptr<Core> core = Core::create();
  std::shared_ptr<FakeUnit> unit = std::make_shared<FakeUnit>();
  std::atomic<int> failure{0};
  std::atomic<int64_t> failedAt{0};
  std::atomic<int> formats{0};

  Rig() {
    core->listen(
        [this](Failure f) {
          failedAt = nowNs();
          failure = static_cast<int>(f);
        },
        [this](double, uint32_t) { formats += 1; });
    core->setFormat(48000, 512);
    core->setUnit(unit, 48000, 512);
    AUD_CHECK(eventually([&] { return core->idle(); }));
  }
  ~Rig() { core->close(); }

  Core::Block block(int64_t waitNs = 200 * kMs) {
    core->midi().clear();
    core->ask(128, false);
    return core->await(nowNs() + waitNs);
  }
};

}  // namespace

AUD_TEST(a_core_renders_the_block_it_was_asked_for) {
  Rig rig;
  for (int i = 1; i <= 20; ++i) {
    rig.unit->level = static_cast<float>(i);
    const Core::Block block = rig.block();
    AUD_CHECK(block.inTime && block.rendered == Rendered::ok);
    AUD_CHECK(block.left[0] == i && block.right[127] == i);
  }
  AUD_CHECK(rig.core->lateBlocks() == 0);
}

AUD_TEST(a_unit_is_warm_before_anybody_plays_it) {
  Rig rig;
  AUD_CHECK(rig.unit->renders == 1);
  AUD_CHECK(rig.core->waitUntilTaken(0));
  // One that takes its time is not there before it is done.
  rig.unit->sleepNs = 50 * kMs;
  rig.core->setUnit(rig.unit, 48000, 512);
  AUD_CHECK(!rig.core->waitUntilTaken(kMs));
  AUD_CHECK(rig.core->waitUntilTaken(1000 * kMs));
  AUD_CHECK(rig.core->idle() && rig.unit->renders == 2);
}

AUD_TEST(a_unit_that_ends_while_it_warms_up_is_reported) {
  Rig rig;
  auto other = std::make_shared<FakeUnit>();
  other->answer = Rendered::gone;
  rig.core->setUnit(other, 48000, 512);
  AUD_CHECK(eventually([&] { return rig.failure != 0; }));
  AUD_CHECK(!rig.core->idle());
}

AUD_TEST(a_core_does_not_wait_beyond_the_deadline) {
  Rig rig;
  rig.unit->sleepNs = 100 * kMs;
  const int64_t start = nowNs();
  const Core::Block block = rig.block(2 * kMs);
  const int64_t took = nowNs() - start;
  AUD_CHECK(!block.inTime);
  AUD_CHECK(took >= 2 * kMs && took < 60 * kMs);
  AUD_CHECK(rig.core->busy() && !rig.core->idle());
  AUD_CHECK(rig.core->lateBlocks() == 1);
  // It comes back and plays the next block, not the one it was late for.
  AUD_CHECK(eventually([&] { return rig.core->idle(); }));
  rig.unit->level = 7;
  const Core::Block next = rig.block();
  AUD_CHECK(next.inTime && next.left[0] == 7);
  AUD_CHECK(rig.failure == 0);
}

AUD_TEST(a_core_gives_up_a_unit_that_hangs) {
  Rig rig;
  rig.unit->sleepNs = 900 * kMs;
  const int64_t start = nowNs();
  rig.block(kMs);
  AUD_CHECK(eventually([&] {
    rig.core->check(nowNs());
    return rig.failure != 0;
  }));
  AUD_CHECK(rig.failure == static_cast<int>(Failure::hangs));
  AUD_CHECK(rig.failedAt - start < 800 * kMs);
  // It does not come back by itself.
  usleep(500'000);
  AUD_CHECK(!rig.core->idle() && !rig.core->busy());
}

AUD_TEST(a_core_has_more_patience_offline) {
  Rig rig;
  rig.unit->sleepNs = 700 * kMs;
  rig.core->midi().clear();
  rig.core->ask(128, true);
  for (int i = 0; i < 60; ++i) {
    rig.core->check(nowNs());
    usleep(10'000);
  }
  AUD_CHECK(rig.failure == 0);
  AUD_CHECK(rig.core->await(nowNs() + 2000 * kMs).inTime);
}

AUD_TEST(a_unit_that_ends_in_a_block_is_reported_once) {
  Rig rig;
  rig.unit->answer = Rendered::gone;
  AUD_CHECK(rig.block().rendered == Rendered::gone);
  AUD_CHECK(eventually([&] { return rig.failure != 0; }));
  AUD_CHECK(rig.failure == static_cast<int>(Failure::ended));
  rig.failure = 0;
  rig.core->fail(Failure::hangs);
  AUD_CHECK(rig.failure == 0);
  AUD_CHECK(!rig.core->idle());
}

AUD_TEST(a_unit_nobody_renders_is_asked_whether_it_is_there) {
  Rig rig;
  const auto look = [&] { rig.core->check(nowNs()); };
  AUD_CHECK(eventually([&] {
    look();
    return rig.unit->pings > 1;
  }));
  AUD_CHECK(rig.failure == 0);
  rig.unit->there = false;
  AUD_CHECK(eventually([&] {
    look();
    return rig.failure == static_cast<int>(Failure::ended);
  }, 1));
}

AUD_TEST(a_ping_wakes_a_unit_that_nobody_renders) {
  Rig rig;
  const int before = rig.unit->pings;
  rig.core->ping();
  AUD_CHECK(eventually([&] { return rig.unit->pings == before + 1; }, 0.2));
  // One that waits behind a long block is no hang once the block is done.
  rig.unit->sleepNs = 400 * kMs;
  rig.core->midi().clear();
  rig.core->ask(128, true);
  rig.core->ping();
  usleep(300'000);
  AUD_CHECK(rig.core->await(nowNs() + 2000 * kMs).inTime);
  // Once it is answered, this look asks again, as nobody rendered for a while.
  rig.core->check(nowNs() + 450 * kMs);
  AUD_CHECK(eventually([&] { return rig.unit->pings >= before + 2; }, 0.2));
  AUD_CHECK(rig.failure == 0);
}

AUD_TEST(another_format_silences_until_its_unit_is_there) {
  Rig rig;
  AUD_CHECK(rig.formats == 1);
  rig.core->setFormat(48000, 512);
  AUD_CHECK(rig.formats == 1 && rig.core->idle());
  rig.core->setFormat(44100, 256);
  AUD_CHECK(rig.formats == 2 && !rig.core->idle() && !rig.core->busy());
  // One for a format nobody wants any more changes nothing.
  rig.core->setUnit(rig.unit, 48000, 512);
  usleep(50'000);
  AUD_CHECK(!rig.core->idle());
  rig.core->setUnit(rig.unit, 44100, 256);
  AUD_CHECK(eventually([&] { return rig.core->idle(); }));
}

AUD_TEST(a_format_named_before_the_plugin_listens_reaches_it) {
  auto core = Core::create();
  core->setFormat(44100, 256);
  double rate = 0;
  core->listen(nullptr, [&](double r, uint32_t) { rate = r; });
  AUD_CHECK(rate == 44100);
  core->close();
}

AUD_TEST(a_core_lets_go_of_its_unit) {
  Rig rig;
  std::weak_ptr<FakeUnit> weak = rig.unit;
  rig.unit = nullptr;
  rig.core->setUnit(nullptr, 48000, 512);
  AUD_CHECK(eventually([&] { return weak.expired(); }));
  AUD_CHECK(!rig.core->idle());
}

AUD_TEST(a_core_closes_while_its_unit_hangs) {
  std::weak_ptr<Core> weak;
  std::shared_ptr<FakeUnit> unit;
  {
    Rig rig;
    weak = rig.core;
    unit = rig.unit;
    unit->sleepNs = 200 * kMs;
    rig.block(kMs);
  }
  AUD_CHECK(!weak.expired());  // its thread still sits in the unit
  AUD_CHECK(eventually([&] { return weak.expired(); }));
  AUD_CHECK(unit.use_count() == 1);
}

AUD_TEST(a_number_names_a_core_while_it_is_open) {
  auto core = Core::create();
  const uint64_t number = core->number();
  AUD_CHECK(number != 0 && Core::find(number) == core);
  AUD_CHECK(Core::find(number + 1) == nullptr);
  core->close();
  AUD_CHECK(Core::find(number) == nullptr);
}

AUD_TEST(a_core_belongs_to_one_node) {
  auto core = Core::create();
  int a = 0, b = 0;
  AUD_CHECK(core->claim(&a) && core->claim(&a) && !core->claim(&b));
  core->release(&b);
  AUD_CHECK(!core->claim(&b));
  core->release(&a);
  AUD_CHECK(core->claim(&b));
  core->close();
}

AUD_TEST(a_thread_follows_the_workgroup) {
  std::thread([] {
    // Without a device there is none, which is no error.
    WorkgroupMember member;
    member.follow();
    const bool before = member.joined();
    setWorkgroup(nullptr);
    member.follow();
    AUD_CHECK(member.joined() == before);
    member.leave();
    AUD_CHECK(!member.joined());
  }).join();
}
