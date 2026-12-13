#include <3ds.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IR_SHARED_MEMORY_SIZE 0x1000
#define TEXT_MAX_BYTES 112
#define TEXT_MAX_CHARACTERS 37
#define PACKET_HEADER_SIZE 5
#define KEYBOARD_ROWS 4
#define KEYBOARD_COLUMNS 10

static const char keyboard_keys[KEYBOARD_ROWS * KEYBOARD_COLUMNS] =
	"QWERTYUIOP"
	"ASDFGHJKL?"
	"ZXCVBNM012"
	"3456789 .,";
static char text[TEXT_MAX_BYTES + 1];
static size_t text_length;
static size_t selected_key;
static bool uppercase;

static char selected_character(void)
{
	char character = keyboard_keys[selected_key];
	if (uppercase && character >= 'a' && character <= 'z')
		character = (char)(character - 'a' + 'A');
	else if (!uppercase && character >= 'A' && character <= 'Z')
		character = (char)(character - 'A' + 'a');
	return character;
}

static void draw_keyboard(const char* status)
{
	consoleClear();

	printf("TextIR - text sender\n");
	printf("Text (%lu/%d): %s\n\n",
		(unsigned long)text_length, TEXT_MAX_CHARACTERS, text);
	printf("%s\n", status);
	printf("Y: FINISH and send    START: exit\n");
	printf("D-pad/Circle Pad: move  A: type  B: delete  R: case\n\n");

	for (int row = 0; row < KEYBOARD_ROWS; row++)
	{
		for (int column = 0; column < KEYBOARD_COLUMNS; column++)
		{
			size_t key = (size_t)(row * KEYBOARD_COLUMNS + column);
			char character = keyboard_keys[key];
			if (uppercase && character >= 'a' && character <= 'z')
				character = (char)(character - 'a' + 'A');
			else if (!uppercase && character >= 'A' && character <= 'Z')
				character = (char)(character - 'A' + 'a');

			if (key == selected_key)
				printf("[%c] ", character);
			else
				printf(" %c  ", character);
		}
		printf("\n");
	}

	printf("\nSelected: %c%s\n", selected_character(), uppercase ? " (uppercase)" : "");
}

static void append_selected_character(void)
{
	if (text_length >= TEXT_MAX_CHARACTERS)
		return;

	text[text_length++] = selected_character();
	text[text_length] = '\0';
}

static void erase_last_character(void)
{
	if (text_length == 0)
		return;

	text[--text_length] = '\0';
}

static void move_selection(u32 keys)
{
	int row = (int)(selected_key / KEYBOARD_COLUMNS);
	int column = (int)(selected_key % KEYBOARD_COLUMNS);

	if (keys & KEY_LEFT)
		column--;
	else if (keys & KEY_RIGHT)
		column++;
	else if (keys & KEY_UP)
		row--;
	else if (keys & KEY_DOWN)
		row++;

	if (row < 0)
		row = 0;
	if (row >= KEYBOARD_ROWS)
		row = KEYBOARD_ROWS - 1;
	if (column < 0)
		column = 0;
	if (column >= KEYBOARD_COLUMNS)
		column = KEYBOARD_COLUMNS - 1;

	selected_key = (size_t)(row * KEYBOARD_COLUMNS + column);
}

static void wait_for_start(void)
{
	printf("Press START to exit.\n");
	while (aptMainLoop())
	{
		hidScanInput();
		if (hidKeysDown() & KEY_START)
			break;
		gspWaitForVBlank();
	}
}

static void print_result(const char* label, Result result)
{
	printf("%s: 0x%08lX\n", label, (unsigned long)result);
	printf("Level %lu, summary %lu, module %lu, description 0x%03lX\n",
		(unsigned long)R_LEVEL(result),
		(unsigned long)R_SUMMARY(result),
		(unsigned long)R_MODULE(result),
		(unsigned long)R_DESCRIPTION(result));
}

static bool send_text(const char* text)
{
	u8 packet[PACKET_HEADER_SIZE + TEXT_MAX_BYTES];
	size_t text_size = strlen(text);

	if (text_size == 0 || text_size > TEXT_MAX_BYTES)
		return false;

	memcpy(packet, "CYD1", 4);
	packet[4] = (u8)text_size;
	memcpy(packet + PACKET_HEADER_SIZE, text, text_size);

	Result result = iruSendData(packet, (u32)(PACKET_HEADER_SIZE + text_size), true);
	if (R_FAILED(result))
	{
		printf("IR send failed: 0x%08lX\n", (unsigned long)result);
		return false;
	}

	return true;
}

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_TOP, NULL);

	void* shared_memory = memalign(0x1000, IR_SHARED_MEMORY_SIZE);
	if (shared_memory == NULL)
	{
		printf("Could not allocate IR memory.\n");
		wait_for_start();
		gfxExit();
		return 1;
	}

	printf("IR shared memory: %p\n", shared_memory);
	printf("Address alignment: 0x%lX\n",
		(unsigned long)((u32)shared_memory & 0xFFF));

	Result result;
	Handle test_memory_block;
	result = svcCreateMemoryBlock(&test_memory_block, (u32)shared_memory,
		IR_SHARED_MEMORY_SIZE, MEMPERM_READ, MEMPERM_READWRITE);
	if (R_FAILED(result))
	{
		printf("Shared-memory block check failed.\n");
		print_result("Memory block", result);
		wait_for_start();
		free(shared_memory);
		gfxExit();
		return 1;
	}
	svcCloseHandle(test_memory_block);

	Handle ir_service;
	result = srvGetServiceHandle(&ir_service, "ir:u");
	if (R_FAILED(result))
	{
		printf("Could not open the 3DS IR service.\n");
		print_result("Service open", result);
		printf("Install the latest TextIR CIA and relaunch it.\n");
		wait_for_start();
		free(shared_memory);
		gfxExit();
		return 1;
	}
	svcCloseHandle(ir_service);

	result = iruInit((u32*)shared_memory, IR_SHARED_MEMORY_SIZE);
	if (R_FAILED(result))
	{
		printf("IRU init failed after service and memory checks.\n");
		print_result("IRU init", result);
		wait_for_start();
		free(shared_memory);
		gfxExit();
		return 1;
	}

	draw_keyboard("Ready to type.");

	while (aptMainLoop())
	{
		hidScanInput();
		u32 keys_down = hidKeysDown();
		u32 keys_repeat = hidKeysDownRepeat();
		bool keyboard_changed = false;
		const char* status = "Ready.";

		if (keys_down & KEY_START)
			break;

		if (keys_repeat & (KEY_LEFT | KEY_RIGHT | KEY_UP | KEY_DOWN))
		{
			move_selection(keys_repeat);
			keyboard_changed = true;
		}

		if (keys_down & KEY_A)
		{
			append_selected_character();
			keyboard_changed = true;
		}

		if (keys_down & KEY_B)
		{
			erase_last_character();
			keyboard_changed = true;
		}

		if (keys_down & KEY_R)
		{
			uppercase = !uppercase;
			keyboard_changed = true;
		}

		if (keys_down & KEY_Y)
		{
			if (text_length == 0)
				status = "Type some text before sending.";
			else
				status = send_text(text) ? "IR transfer completed." : "IR transfer failed.";
			keyboard_changed = true;
		}

		if (keyboard_changed)
			draw_keyboard(status);

		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();
	}

	iruExit();
	free(shared_memory);
	gfxExit();
	return 0;
}
