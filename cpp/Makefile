CXX ?= g++
CXXFLAGS ?= -O2 -std=c++17
all: zippy10 zippy12 ablate
zippy10: zippy10.cpp
	$(CXX) $(CXXFLAGS) -o $@ $<
zippy12: zippy12.cpp zippy10.cpp
	$(CXX) $(CXXFLAGS) -ffp-contract=off -o $@ zippy12.cpp
ablate: ablate.cpp zippy10.cpp
	$(CXX) $(CXXFLAGS) -o $@ ablate.cpp
test: zippy10 zippy12
	python3 ../python/test_v10.py && python3 test_cpp.py && python3 test_cpp12.py
clean:
	rm -f zippy10 zippy12 ablate
