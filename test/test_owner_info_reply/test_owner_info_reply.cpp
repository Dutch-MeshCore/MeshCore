#include <gtest/gtest.h>
#include <cstring>
#include <string>

#include <helpers/OwnerInfoReply.h>

namespace {

const char* OBSERVER_VERSION = "v1.19.0.1-dev-dutchmeshcore.nl-observer-mqtt-dda00b5";
const char* LONG_NAME = "1234567890123456789012345678901";   // 31, the most a node name holds

// Reply buffer with guard bytes behind it.
struct Reply {
  uint8_t data[MAX_PACKET_PAYLOAD];
  uint8_t guard[64];

  Reply() {
    memset(data, 0xEE, sizeof(data));
    memset(guard, 0xEE, sizeof(guard));
  }
  bool guardIntact() const {
    for (uint8_t b : guard) if (b != 0xEE) return false;
    return true;
  }
  std::string text(size_t len) const { return std::string((const char*)&data[4], len - 4); }
};

}  // namespace

TEST(OwnerInfoReply, ShortTextIsUnchanged) {
  Reply r;
  size_t len = mesh::writeOwnerInfoReply(r.data, 4, "v1.19.0", "Node", "Owner line 1\nline 2");
  EXPECT_EQ("v1.19.0\nNode\nOwner line 1\nline 2", r.text(len));
  EXPECT_EQ(0, r.data[len]);
  EXPECT_EQ(0xEE, r.data[3]);   // the tag in front is left alone
}

TEST(OwnerInfoReply, EmptyOwnerKeepsItsLine) {
  Reply r;
  size_t len = mesh::writeOwnerInfoReply(r.data, 4, "v1", "Node", "");
  EXPECT_EQ("v1\nNode\n", r.text(len));
}

TEST(OwnerInfoReply, LongestSettingsStayInsideTheBuffer) {
  Reply r;
  std::string owner(119, 'o');
  size_t len = mesh::writeOwnerInfoReply(r.data, 4, OBSERVER_VERSION, LONG_NAME, owner.c_str());
  EXPECT_TRUE(r.guardIntact());
  EXPECT_EQ((size_t)mesh::MAX_RESPONSE_DATA, len);
  // version and name are complete, only the owner text is shorter
  std::string head = std::string(OBSERVER_VERSION) + "\n" + LONG_NAME + "\n";
  EXPECT_EQ(head + std::string(len - 4 - head.size(), 'o'), r.text(len));
}

TEST(OwnerInfoReply, ReplyThatJustFitsIsComplete) {
  Reply r;
  std::string owner(mesh::MAX_RESPONSE_DATA - 4 - 8, 'o');   // "v1\nNode\n" is 8 bytes
  size_t len = mesh::writeOwnerInfoReply(r.data, 4, "v1", "Node", owner.c_str());
  EXPECT_EQ("v1\nNode\n" + owner, r.text(len));

  owner += 'x';
  len = mesh::writeOwnerInfoReply(r.data, 4, "v1", "Node", owner.c_str());
  EXPECT_EQ((size_t)mesh::MAX_RESPONSE_DATA, len);
  EXPECT_EQ('o', r.data[len - 1]);
}

// The longest reply is the longest one Mesh::createDatagram() accepts.
TEST(OwnerInfoReply, LimitMatchesWhatCanBeSent) {
  EXPECT_EQ(MAX_PACKET_PAYLOAD, mesh::MAX_RESPONSE_DATA + CIPHER_MAC_SIZE + CIPHER_BLOCK_SIZE - 1);
}

TEST(OwnerInfoReply, CharacterIsNeverCutInHalf) {
  const std::string battery = "\xF0\x9F\x94\x8B";   // 4 bytes
  const size_t room = mesh::MAX_RESPONSE_DATA - 4 - 8;
  for (size_t fits = 0; fits <= 4; fits++) {       // how much of the character still fits
    Reply r;
    std::string before(room - fits, 'o');
    size_t len = mesh::writeOwnerInfoReply(r.data, 4, "v1", "Node", (before + battery + "tail").c_str());
    EXPECT_EQ("v1\nNode\n" + before + (fits == 4 ? battery : ""), r.text(len)) << "fits " << fits;
    EXPECT_EQ(0, r.data[len]);
  }
}

int main(int argc, char** argv) {
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
