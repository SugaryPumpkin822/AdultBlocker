#include "admin/admin.hpp"
#ifdef PORNBLOCK_AI
#include "inference/classifier.hpp"
#endif
#include <iostream>

int main(int argc, char** argv) {
    try {
        pb::Admin::Scorer scorer;
#ifdef PORNBLOCK_AI
        std::shared_ptr<pb::ai::Classifier> model;
        scorer = [model, path = pb::model_path(argv[0])](const std::string& d) mutable {
            if (!model) model = std::make_shared<pb::ai::Classifier>(path);
            return model->score(d);
        };
#endif
        pb::Admin admin(pb::default_data_dir(), scorer);
        std::cout << admin.run({argv + 1, argv + argc});
        return 0;
    } catch (const std::exception& e) {
        std::cerr << "error: " << e.what() << "\n(most commands need an administrator prompt)\n";
        return 1;
    }
}
