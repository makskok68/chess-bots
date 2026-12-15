# Makefile для c/ — сборка и установка C++-движков одной командой.
#
#   make bitch-slay        — собрать и установить один движок (.bb упадёт в bpy/bb/)
#   make all               — собрать и установить все
#   make clean             — почистить все
#   make help              — список
#
# Not Hard здесь нет: он питоновский (bpy/not-hard.bpy), бедняге нечего собирать.
#
# CXX пробрасывается в под-make автоматически (make CXX=clang++ bitch-slay).

ENGINES := extra-hard not-impossible impossible extra-impossible slay bitch-slay see

.PHONY: all install clean help $(ENGINES) slay-bitch

all install: $(ENGINES)

clean:
	@for d in $(ENGINES); do $(MAKE) -C $$d clean; done

help:
	@echo "Движки: $(ENGINES)"
	@echo "  make <движок>     — собрать и установить один (например: make bitch-slay)"
	@echo "  make all          — собрать и установить все"
	@echo "  make clean        — почистить все"
	@echo "  make CXX=clang++ <цель> — компилятор пробросится во вложенные сборки"
	@echo "Not Hard не здесь — он питоновский."

$(ENGINES):
	$(MAKE) -C $@ install

# Для тех, кто путает кличку с линейкой
slay-bitch:
	$(MAKE) -C bitch-slay install
