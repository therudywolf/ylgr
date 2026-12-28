// Compile against both local clones. All identifiers and frames below are synthetic.
#include "YlgrHub.h"
#include "YlgrPendingRequest.h"
#include "YlgrTrace.h"
#include <helpers/YlgrCommand.h>
#include "YlgrRepeater.h"
#include <cstdio>
#include <cstring>
#include <stdexcept>

#define CHECK(test) do { if (!(test)) throw std::runtime_error(#test); } while (false)

static void preset() {
  char fromPanel[] = "868.731018,62.5,7,7";
  char fromGuide[] = "868.731,62.5,7,7";
  char partial[] = "868.731018,62.5,7";
  YlgrCommand::RadioParams a{}, b{};
  CHECK(YlgrCommand::parseRadio(fromPanel, false, a, true));
  CHECK(YlgrCommand::parseRadio(fromGuide, false, b, true));
  CHECK(!YlgrCommand::parseRadio(partial, false, b, true));
  CHECK(a.freq == b.freq && a.bw == 62.5f && a.sf == 7 && a.cr == 7);
  std::puts("PASS MOW commands: UI and manual input agree at float32 precision");
}

static void status() {
  uint8_t peer[PUB_KEY_SIZE]{1}, other[PUB_KEY_SIZE]{2};
  ylgr::HubRequest pager;
  YlgrPendingRequest phone;
  const uint32_t t = UINT32_MAX - 1000;
  pager.start(peer, 45, t);
  phone.begin(YlgrPendingRequest::Status, peer, 46, t, 6000);
  uint8_t response[60]{};
  CHECK(!pager.accept(other, 45, t+10, 6000));
  CHECK(!pager.accept(peer, 46, t+20, 6000));
  CHECK(phone.take(peer, 45, response, sizeof(response), t+30) == YlgrPendingRequest::None);
  CHECK(pager.accept(peer, 45, t+5999, 6000));
  CHECK(phone.take(peer, 46, response, sizeof(response), t+5999) == YlgrPendingRequest::Status);
  pager.start(peer, 47, t);
  CHECK(!pager.accept(peer, 47, t+6000, 6000));
  std::puts("PASS parallel STATUS requests, different peer, deadlines and rollover");
}

static void login() {
  using Request = YlgrPendingRequest;
  using Access = ylgr::HubAccess;
  uint8_t id[PUB_KEY_SIZE]{1}, other[PUB_KEY_SIZE]{2};
  uint8_t reply[13]{};
  Request request;
  Access access;
  for (int admin : {0, 1}) {
    request.begin(Request::Login, id, 11, 0, 6000);
    access.begin(id);
    reply[6] = admin;
    reply[7] = admin ? 3 : 0;
    CHECK(request.take(other, 20, reply, sizeof(reply), 20) == Request::None);
    CHECK(request.take(id, 20, reply, sizeof(reply), 21) == Request::Login);
    access.matched(id, reply, sizeof(reply));
    CHECK(access.forPeer(id) == (admin ? Access::Admin : Access::Guest));
    CHECK(access.forPeer(other) == Access::Unknown);
    access.revoke(id);
    CHECK(access.forPeer(id) == Access::Unknown);
  }
  std::puts("PASS single LOGIN, guest/admin, foreign reply and revocation");
  request.beginRepeaterLogin(id, 50, 0, 6000);
  request.beginRepeaterLogin(id, 51, 100, 6000);
  CHECK(request.take(id, 200, reply, sizeof(reply), 130) == Request::None);
  uint8_t echoed[16] = {200,0,0,0,0,0,1,3,50,0,0,0,2,'Y','L',1};
  CHECK(request.take(id, 200, echoed, sizeof(echoed), 140) == Request::None);
  echoed[6] = echoed[7] = 0;
  echoed[8] = 51;
  CHECK(request.take(id, 200, echoed, sizeof(echoed), 150) == Request::Login);
  CHECK(request.take(id, 200, echoed, sizeof(echoed), 160) == Request::None);
  std::puts("PASS overlapping LOGIN: ambiguous legacy and stale admin rejected, fresh guest accepted once");
}

static void traceAndText() {
  uint8_t hops[18]{}, peer[PUB_KEY_SIZE]{7,8}, result[MAX_PATH_SIZE]{};
  for (int i=0; i<18; ++i) hops[i] = i+1;
  CHECK(ylgr::traceRoundTrip(result, hops, 0x48, peer) == 34);
  CHECK(!std::memcmp(result, hops, 16) && !std::memcmp(result+16, peer, 2));
  for (int i=0; i<8; ++i) CHECK(!std::memcmp(result+18+2*i, hops+14-2*i, 2));
  CHECK(ylgr::traceRoundTrip(result, hops, 0x49, peer) == 0);
  CHECK(ylgr::traceRoundTrip(result, hops, 0x81, peer) == 0);
  ylgr::Alerts alerts;
  const char msg[] = u8"Проверка репитера · Ё";
  alerts.schedule(ylgr::AlertKind::Boot, msg, 41, 0);
  int seen = 0;
  auto send = [&](const char* text, uint32_t stamp, bool flood) {
    CHECK(flood && stamp == 41 && std::strcmp(text, msg) == 0);
    ++seen;
  };
  alerts.poll(11999, send);
  CHECK(seen == 0);
  alerts.poll(12000, send);
  alerts.poll(24000, send);
  CHECK(seen == 1);
  std::puts("PASS 2-byte TRACE (8 hops), unsupported routes and UTF-8 alert retry");
}

int main() {
  try {
    preset();
    status();
    login();
    traceAndText();
  } catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
  }
}
