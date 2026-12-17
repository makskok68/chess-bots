# Makefile для Extra Impossible UCI (Disservin/chess-library, header-only)

CXX      ?= g++
CXXFLAGS ?= -std=c++17 -O3 -march=native -flto -Wall -Wextra -Wpedantic
LDFLAGS  ?= -flto

# Общая chess-library теперь одна, в c/include/
CPPFLAGS += -I../include

TARGET   := extra-impossible
SRC      := core.cpp pve.cpp pvp.cpp pvb.cpp main.cpp
OBJ      := $(SRC:.cpp=.o)
DEP      := $(OBJ:.o=.d)

BB_DIR   := ../../bpy/bb
BB_FILE  := $(BB_DIR)/extra-impossible.bb

.PHONY: all install clean debug release

all: $(TARGET)

$(TARGET): $(OBJ)
	$(CXX) $(CXXFLAGS) $(OBJ) -o $@ $(LDFLAGS)

%.o: %.cpp ../include/chess.hpp
	$(CXX) $(CPPFLAGS) -MMD -MP $(CXXFLAGS) -c $< -o $@

# Собрать и положить готовый .bb в bpy/bb/ (сервер подхватит при старте)
install: $(TARGET)
	cp $(TARGET) $(BB_FILE)

# Переносимая сборка без -march=native
release: CXXFLAGS := -std=c++17 -O3 -Wall -Wextra -Wpedantic
release: LDFLAGS  :=
release: clean $(TARGET)

debug: CXXFLAGS := -std=c++17 -O0 -g3 -Wall -Wextra -Wpedantic \
                   -fsanitize=address,undefined -fno-omit-frame-pointer
debug: LDFLAGS  := -fsanitize=address,undefined
debug: clean $(TARGET)

clean:
	rm -f $(OBJ) $(DEP) $(TARGET) extra-impossible.bb

-include $(DEP)
