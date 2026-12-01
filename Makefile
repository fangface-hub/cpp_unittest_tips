CXX ?= g++
CXXSTD ?= c++17
DATASET_DIR ?= third_party/CppDatasetUtil
DATASET_LIB := $(DATASET_DIR)/build/libcppdatasetutil.a
BUILD := build

CPPFLAGS += -Isrc -Itest
# CppDatasetUtil is used by the test only, never by src/.
TEST_CPPFLAGS := -I$(DATASET_DIR)/Include
CXXFLAGS ?= -O0 -g -Wall -Wextra

# SUTReal.o (the real SUT.cpp, renamed) is the only instrumented object, so
# coverage covers only the SUT. SUTStub.o holds the stub method bodies.
SUT_OBJ := $(BUILD)/SUTReal.o
STUB_OBJ := $(BUILD)/SUTStub.o
TEST_OBJ := $(BUILD)/test_sut.o
TEST_BIN := $(BUILD)/test_sut

.PHONY: all test coverage clean

all: $(TEST_BIN)

$(DATASET_LIB):
	git submodule update --init $(DATASET_DIR)
	$(MAKE) -C $(DATASET_DIR) static

$(BUILD):
	mkdir -p $@

$(SUT_OBJ): test/SUTReal.cpp src/SUT.cpp src/SUT.h | $(BUILD)
	$(CXX) -std=$(CXXSTD) $(CPPFLAGS) $(CXXFLAGS) --coverage -c $< -o $@

$(STUB_OBJ): test/SUTStub.cpp src/SUT.h test/SUTStub.h | $(BUILD)
	$(CXX) -std=$(CXXSTD) $(CPPFLAGS) $(CXXFLAGS) -c $< -o $@

$(TEST_OBJ): test/test_sut.cpp test/SUTStub.h | $(BUILD) $(DATASET_LIB)
	$(CXX) -std=$(CXXSTD) $(CPPFLAGS) $(TEST_CPPFLAGS) $(CXXFLAGS) \
		--include SUTStub.h -c $< -o $@

$(TEST_BIN): $(TEST_OBJ) $(STUB_OBJ) $(SUT_OBJ) $(DATASET_LIB)
	$(CXX) --coverage $^ -o $@

test: $(TEST_BIN)
	rm -f $(BUILD)/*.gcda
	./$(TEST_BIN)

# Fails unless line coverage of src/SUT.cpp is 100%.
# Branch figures are printed for reference only: they include compiler-generated
# exception and std::string edges that cannot be exercised from the test.
coverage: test
	cd $(BUILD) && gcov -b -c SUTReal.o > gcov.txt && cat gcov.txt
	@cd $(BUILD) && awk "/^File 'src\/SUT.cpp'/{f=1;next} f&&/^Lines executed/{print; exit !(\$$2==\"executed:100.00%\")}" gcov.txt \
		&& echo "OK: 100% line coverage" || { echo "FAIL: line coverage below 100%"; exit 1; }

.PHONY: clean
clean:
	rm -rf $(BUILD)
