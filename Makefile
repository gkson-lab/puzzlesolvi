# builds the core as a command line tool for the tests: make -j4 && python3 Tests/test_core.py
CXX ?= clang++
FLAGS = -std=c++17 -O2 -DNDEBUG -DIS_64BIT -DUSE_PTHREADS -w -pthread -MMD
SRC = $(wildcard Core/*.cpp Core/stockfish/*.cpp Core/stockfish/syzygy/*.cpp Tests/*.cpp)
OBJ = $(SRC:%.cpp=build/%.o)
build/cli: $(OBJ)
	$(CXX) -pthread $^ -o $@
build/%.o: %.cpp
	@mkdir -p $(@D)
	$(CXX) $(FLAGS) -c $< -o $@
-include $(OBJ:.o=.d)
