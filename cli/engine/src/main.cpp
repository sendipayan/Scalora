#include <iostream>
#include <string>

int main(int argc, char* argv[]) {

    if (argc < 2) {
        std::cerr << "Usage: scalora-engine <project-path>\n";
        return 1;
    }
    std::cout<<"Engine running...\n";
    for(int i=0;i<argc;i++){
        std::cout<<argv[i]<<"\n";
    }
    std::cout<<"\n";
    std::string projectPath = argv[1];

    std::cout << "Scalora Engine Started\n";
    std::cout << "Analyzing: " << projectPath << "\n";

    std::cout << "Analysis completed!\n";

    return 0;
}