// Received packets and stored values that are shorter or longer than the code
// reading them expects. Bytes past payload_len are left over from an earlier
// packet in the same buffer, so each test plants a "good" value there: code
// that looks past the end acts on it, code that checks the length does not.
#include <gtest/gtest.h>
#include <cstring>

#include "Dispatcher.cpp"
#include "Mesh.cpp"
#include "helpers/DynamicConfigSerializer.h"

namespace mesh {

Identity::Identity() { memset(pub_key, 0, sizeof(pub_key)); }
bool Identity::verify(const uint8_t*, const uint8_t*, int) const { return true; }
LocalIdentity::LocalIdentity() : Identity() { memset(prv_key, 0, sizeof(prv_key)); }
void LocalIdentity::sign(uint8_t* sig, const uint8_t*, int) const { memset(sig, 0, SIGNATURE_SIZE); }
void LocalIdentity::calcSharedSecret(uint8_t* secret, const uint8_t*) const { memset(secret, 0x11, PUB_KEY_SIZE); }

}  // namespace mesh

namespace {

class DummyRadio : public mesh::Radio {
public:
  int recvRaw(uint8_t*, int) override { return 0; }
  uint32_t getEstAirtimeFor(int) override { return 10; }
  float packetScore(float, int) override { return 1.0f; }
  bool startSendRaw(const uint8_t*, int) override { return true; }
  bool isSendComplete() override { return true; }
  void onSendFinished() override {}
  bool isInRecvMode() const override { return true; }
};

class DummyMillis : public mesh::MillisecondClock {
public:
  unsigned long getMillis() override { return 1000; }
};

class DummyRNG : public mesh::RNG {
public:
  void random(uint8_t* dest, size_t len) override { memset(dest, 0x42, len); }
};

class DummyRTC : public mesh::RTCClock {
public:
  uint32_t getCurrentTime() override { return 1700000000; }
  void setCurrentTime(uint32_t) override {}
};

class DummyPackets : public mesh::PacketManager {
public:
  mesh::Packet* allocNew() override { return nullptr; }
  void free(mesh::Packet*) override {}
  void queueOutbound(mesh::Packet*, uint8_t, uint32_t) override {}
  mesh::Packet* getNextOutbound(uint32_t) override { return nullptr; }
  int getOutboundCount(uint32_t) const override { return 0; }
  int getOutboundTotal() const override { return 0; }
  int getFreeCount() const override { return 16; }
  mesh::Packet* getOutboundByIdx(int) override { return nullptr; }
  mesh::Packet* removeOutboundByIdx(int) override { return nullptr; }
  void queueInbound(mesh::Packet*, uint32_t) override {}
  mesh::Packet* getNextInbound(uint32_t) override { return nullptr; }
};

class DummyTables : public mesh::MeshTables {
public:
  bool wasSeen(const mesh::Packet*) override { return false; }
  void markSeen(const mesh::Packet*) override {}
  void clear(const mesh::Packet*) override {}
};

const uint8_t SECRET[PUB_KEY_SIZE] = { 0x11 };

class TestMesh : public mesh::Mesh {
public:
  int traces = 0, controls = 0, paths = 0;
  uint8_t last_extra_len = 0;

  TestMesh(mesh::Radio& radio, mesh::MillisecondClock& ms, mesh::RNG& rng,
           mesh::RTCClock& rtc, mesh::PacketManager& mgr, mesh::MeshTables& tables)
      : mesh::Mesh(radio, ms, rng, rtc, mgr, tables) {}

  using mesh::Mesh::onRecvPacket;

  bool allowPacketForward(const mesh::Packet*) override { return true; }
  int searchPeersByHash(const uint8_t*) override { return 1; }
  void getPeerSharedSecret(uint8_t* dest, int) override { memcpy(dest, SECRET, PUB_KEY_SIZE); }
  void onControlDataRecv(mesh::Packet*) override { controls++; }
  void onTraceRecv(mesh::Packet*, uint32_t, uint32_t, uint8_t, const uint8_t*, const uint8_t*, uint8_t) override { traces++; }
  bool onPeerPathRecv(mesh::Packet*, int, const uint8_t*, uint8_t*, uint8_t, uint8_t, uint8_t*, uint8_t extra_len) override {
    paths++;
    last_extra_len = extra_len;
    return false;
  }
};

struct InputBounds : public ::testing::Test {
  DummyRadio radio;
  DummyMillis ms;
  DummyRNG rng;
  DummyRTC rtc;
  DummyPackets mgr;
  DummyTables tables;
  TestMesh node{radio, ms, rng, rtc, mgr, tables};
  mesh::Packet pkt;

  void SetUp() override {
    node.self_id.pub_key[0] = 0xAB;
    node.self_id.pub_key[1] = 0xCD;
    memset(pkt.payload, 0, sizeof(pkt.payload));
    memset(pkt.path, 0, sizeof(pkt.path));
    pkt.path_len = 0;
  }

  void trace(uint8_t flags, uint8_t payload_len) {
    pkt.header = ROUTE_TYPE_DIRECT | (PAYLOAD_TYPE_TRACE << PH_TYPE_SHIFT);
    pkt.payload[8] = flags;
    pkt.payload[9] = 0xAB;   // our own hash
    pkt.payload[10] = 0xCD;
    pkt.payload_len = payload_len;
  }

  void path(uint8_t path_len) {   // one 16-byte cipher block: path_len + 15 bytes
    uint8_t plain[16] = { path_len };
    pkt.header = ROUTE_TYPE_FLOOD | (PAYLOAD_TYPE_PATH << PH_TYPE_SHIFT);
    pkt.payload[0] = 0xAB;
    pkt.payload[1] = 0x01;
    pkt.payload_len = 2 + mesh::Utils::encryptThenMAC(SECRET, &pkt.payload[2], plain, sizeof(plain));
  }
};

}  // namespace

TEST_F(InputBounds, TraceShorterThanItsHeaderIsDropped) {
  for (uint8_t len = 0; len < 9; len++) {
    trace(0, len);
    EXPECT_EQ(ACTION_RELEASE, node.onRecvPacket(&pkt)) << (int)len;
  }
  EXPECT_EQ(0, node.traces);
}

TEST_F(InputBounds, TraceWithHalfAHopHashIsNotForwarded) {
  trace(1, 10);   // 2-byte hashes, but only one byte of the next one arrived
  EXPECT_EQ(ACTION_RELEASE, node.onRecvPacket(&pkt));
}

TEST_F(InputBounds, CompleteTraceStillWorks) {
  trace(1, 11);
  EXPECT_NE(ACTION_RELEASE, node.onRecvPacket(&pkt));   // we are the next hop
  EXPECT_EQ(0, node.traces);

  pkt.path_len = 0;
  trace(0, 9);    // header only: the end of the path
  node.onRecvPacket(&pkt);
  EXPECT_EQ(1, node.traces);
}

TEST_F(InputBounds, EmptyControlPacketIsIgnored) {
  pkt.header = ROUTE_TYPE_DIRECT | (PAYLOAD_TYPE_CONTROL << PH_TYPE_SHIFT);
  pkt.payload[0] = 0x80;
  pkt.payload_len = 0;
  node.onRecvPacket(&pkt);
  EXPECT_EQ(0, node.controls);

  pkt.payload_len = 1;
  node.onRecvPacket(&pkt);
  EXPECT_EQ(1, node.controls);
}

TEST_F(InputBounds, PathLongerThanThePacketIsRejected) {
  path(15);       // the hops fit, the type byte after them does not
  node.onRecvPacket(&pkt);
  path(63);
  node.onRecvPacket(&pkt);
  path(0x80 | 20);  // 20 hops of 3 bytes
  node.onRecvPacket(&pkt);
  EXPECT_EQ(0, node.paths);
}

TEST_F(InputBounds, PathThatFitsIsAccepted) {
  path(14);
  node.onRecvPacket(&pkt);
  EXPECT_EQ(1, node.paths);
  EXPECT_EQ(0, node.last_extra_len);

  path(3);
  node.onRecvPacket(&pkt);
  EXPECT_EQ(2, node.paths);
  EXPECT_EQ(11, node.last_extra_len);
}

TEST(ConfigBounds, GetByKeyStaysInsideTheBuffer) {
  DynamicConfigSerializer data;
  ASSERT_TRUE(data.setByKey("name", "abcdefghijkl"));

  char buf[9];
  memset(buf, 0x7E, sizeof(buf));
  ASSERT_TRUE(data.getByKey("name", buf, 8));   // 8 bytes, terminator included
  EXPECT_STREQ("abcdefg", buf);
  EXPECT_EQ(0x7E, buf[8]);
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
