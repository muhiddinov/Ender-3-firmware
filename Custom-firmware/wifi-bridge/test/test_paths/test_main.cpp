#include <PathUtil.h>
#include <unity.h>
#define EQ(a, b) TEST_ASSERT_EQUAL_STRING(a, (b).c_str())
void setUp() {} void tearDown() {}
void test_normalize() {
  EQ("/", path::normalize("")); EQ("/a/b c.gcode", path::normalize("a//b c.gcode/"));
  EQ("", path::normalize("/a/../b")); EQ("", path::normalize("/.upload")); EQ("", path::normalize("/a\\b"));
  EQ("", path::normalize("/a\nb")); EQ("", path::normalize("/a:b")); EQ("", path::normalize("/" + std::string(201, 'x')));
}
void test_url() {
  EQ("/a b+c.gcode", path::fromUrl("http://ender3.local:81/a%20b+c.gcode")); EQ("/", path::fromUrl("http://h"));
  EQ("", path::fromUrl("/%2e%2e/x")); EQ("", path::fromUrl("/a%00b")); EQ("", path::fromUrl("/a%2"));
  EQ("/a%20b%2Bc/%C3%B6", path::percentEncode("/a b+c/\xC3\xB6"));
}
void test_parts() {
  EQ("/", path::parent("/a")); EQ("/a", path::parent("/a/b")); EQ("b", path::base("/a/b"));
  TEST_ASSERT_TRUE(path::contains("/a", "/a/b")); TEST_ASSERT_TRUE(path::contains("/A.g", "/a.G"));
  TEST_ASSERT_FALSE(path::contains("/a", "/ab")); TEST_ASSERT_TRUE(path::contains("/", "/x"));
  TEST_ASSERT_TRUE(path::isGcode("/x.GCODE")); TEST_ASSERT_FALSE(path::isGcode("/x.txt"));
  EQ("a&amp;b", path::xmlEscape("a&b"));
}
void test_trusted() {
  const char* ip = "192.168.1.5";
  TEST_ASSERT_TRUE(path::trustedRequest("ender3.local:81", "http://ender3.local", ip));
  TEST_ASSERT_TRUE(path::trustedRequest("192.168.1.5", "http://192.168.1.5", ip));
  TEST_ASSERT_TRUE(path::trustedRequest("ender3.local", "", ip));
  TEST_ASSERT_FALSE(path::trustedRequest("ender3.local", "https://evil.example", ip));
  TEST_ASSERT_FALSE(path::trustedRequest("evil.example", "http://evil.example", ip));
  TEST_ASSERT_FALSE(path::trustedRequest("ender3.local", "null", ip));
}
int main() { UNITY_BEGIN(); RUN_TEST(test_normalize); RUN_TEST(test_url); RUN_TEST(test_parts); RUN_TEST(test_trusted); return UNITY_END(); }
