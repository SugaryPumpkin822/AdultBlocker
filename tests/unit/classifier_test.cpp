#include "filtering/filter.hpp"
#include "inference/classifier.hpp"
#include <gtest/gtest.h>
#include <fstream>

using namespace pb;

// Reference scores were produced by the Python pipeline with the same model file.
TEST(Classifier, MatchesPythonScores) {
    ai::Classifier c(PB_MODEL);
    EXPECT_NEAR(c.score("example.com"), 0.00526f, 1e-4);
    EXPECT_NEAR(c.score("paypal.com"), 0.94415f, 1e-4);
    EXPECT_NEAR(c.score("free-porn-videos.test"), 0.99879f, 1e-4);
    EXPECT_NEAR(c.score("a.io"), 0.00405f, 1e-4);
    EXPECT_THROW(c.score(""), std::invalid_argument);
    EXPECT_ANY_THROW(ai::Classifier("missing.onnx"));
}

TEST(Classifier, VerifiesModelAndFallsBackToCpu) {
    EXPECT_EQ(ai::sha256("abc"), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    const auto file = std::filesystem::temp_directory_path() / "pb_tampered.onnx";
    std::ofstream(file) << "not the shipped model";
    EXPECT_THROW(ai::Classifier{file}, std::runtime_error);
    std::filesystem::remove(file);
    ai::Classifier c(PB_MODEL, {true, 256, 1000});
    EXPECT_NEAR(c.score("example.com"), 0.00526f, 1e-4);
}

TEST(Classifier, RulesOverrideTheModel) {
    const auto dir = std::filesystem::temp_directory_path() / "pb_ai";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    {
        Database db(dir / "a.db");
        FilterEngine engine(db, {});
        ai::Classifier c(PB_MODEL);
        engine.set_classifier([&](const std::string& d) { return c.score(d); });
        EXPECT_EQ(engine.evaluate("paypal.com").decision, Decision::Review);  // default never blocks on the model alone
        engine.add_rule(RuleList::Allow, "paypal.com");
        EXPECT_EQ(engine.evaluate("paypal.com").decision, Decision::Allow);
        Config block;
        block.ai_action = "block";
        engine.set_config(block);
        EXPECT_EQ(engine.evaluate("free-porn-videos.test").decision, Decision::Block);
        block.ai_enabled = false;
        engine.set_config(block);
        EXPECT_EQ(engine.evaluate("free-porn-videos.test").decision, Decision::Allow);
    }
    std::filesystem::remove_all(dir);
}
