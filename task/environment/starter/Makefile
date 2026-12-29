SOURCES := $(shell find src -name '*.cpp')

jp: $(SOURCES) $(shell find src -name '*.h' -o -name '*.hpp')
	g++ -std=c++17 -O2 -static -Isrc $(SOURCES) -o jp

check: jp
	python3 check.py
