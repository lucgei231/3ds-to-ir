#include <3ds.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define IR_SHARED_MEMORY_SIZE 0x1000
#define TEXT_CHUNK_CHARACTERS 100
#define KEYBOARD_ROWS 4
#define KEYBOARD_COLUMNS 10
#define KEYBOARD_GRID_LEFT 40
#define KEYBOARD_GRID_TOP 48
#define KEYBOARD_KEY_WIDTH 24
#define KEYBOARD_KEY_HEIGHT 32
#define KEYBOARD_ACTION_TOP 184
#define PULSE_ZERO_DELAY_MS 100
#define PULSE_ONE_DELAY_MS 190
#define PULSE_SYNC_DELAY_MS 550
#define PULSE_END_DELAY_MS 700
#define PULSE_CHUNK_PAUSE_MS 3000

static const char keyboard_keys[KEYBOARD_ROWS * KEYBOARD_COLUMNS] =
	"QWERTYUIOP"
	"ASDFGHJKL"
	"ZXCVBNM"
	"012345 6789.,?";
static char* text;
static size_t text_length;
static size_t text_capacity;
static size_t selected_key;
static bool uppercase;
static char send_status[48] = "IR transfer failed.";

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

	printf("TextIR - touch text sender\n");
	printf("Text (%lu characters)\n", (unsigned long)text_length);
	size_t visible_start = text_length > 37 ? text_length - 34 : 0;
	const char* visible_text = text != NULL ? text + visible_start : "";
	printf("%s%s\n", visible_start > 0 ? "..." : "", visible_text);
	printf("%.39s\n", status);
	printf("Touch a key or use D-pad + A\n");
	printf("B/delete  R/case  Y/send\n");

	for (int row = 0; row < KEYBOARD_ROWS; row++)
	{
		printf("     ");
		for (int column = 0; column < KEYBOARD_COLUMNS; column++)
		{
			size_t key = (size_t)(row * KEYBOARD_COLUMNS + column);
			char character = keyboard_keys[key];
			if (uppercase && character >= 'a' && character <= 'z')
				character = (char)(character - 'a' + 'A');
			else if (!uppercase && character >= 'A' && character <= 'Z')
				character = (char)(character - 'A' + 'a');

			if (key == selected_key)
				printf("[%c]", character);
			else
				printf(" %c ", character);
		}
		if (row < KEYBOARD_ROWS - 1)
			printf("\n\n\n\n");
		else
			printf("\n\n\n\n\n\n");
	}

	printf("[DELETE]       [CASE]        [SEND]\n");
}

static bool append_selected_character(void)
{
	if (text_length > (size_t)-1 - 2)
	{
		snprintf(send_status, sizeof(send_status), "Text is too large.");
		return false;
	}

	size_t required_capacity = text_length + 2;
	if (required_capacity > text_capacity)
	{
		size_t new_capacity = text_capacity == 0 ? 64 : text_capacity;
		while (new_capacity < required_capacity)
		{
			if (new_capacity > (size_t)-1 / 2)
			{
				new_capacity = required_capacity;
				break;
			}
			new_capacity *= 2;
		}

		char* new_text = realloc(text, new_capacity);
		if (new_text == NULL)
		{
			snprintf(send_status, sizeof(send_status),
				"Not enough memory for more text.");
			return false;
		}
		text = new_text;
		text_capacity = new_capacity;
	}

	text[text_length++] = selected_character();
	text[text_length] = '\0';
	return true;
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

static bool send_text_chunk(const char* chunk, size_t chunk_size,
	size_t chunk_number)
{
	u8 frame[TEXT_CHUNK_CHARACTERS + 2];

	if (chunk_size == 0 || chunk_size > TEXT_CHUNK_CHARACTERS)
	{
		snprintf(send_status, sizeof(send_status), "Message chunk is invalid.");
		return false;
	}

	frame[0] = (u8)chunk_size;
	memcpy(frame + 1, chunk, chunk_size);
	u8 checksum = frame[0];
	for (size_t i = 0; i < chunk_size; i++)
		checksum ^= frame[i + 1];
	frame[chunk_size + 1] = checksum;

	u8 beacon = 0x55;
	Result result = iruSendData(&beacon, 1, true);
	if (R_FAILED(result))
	{
		snprintf(send_status, sizeof(send_status), "Chunk %lu failed: 0x%08lX",
			(unsigned long)chunk_number, (unsigned long)result);
		return false;
	}

	svcSleepThread((s64)PULSE_SYNC_DELAY_MS * 1000000LL);
	result = iruSendData(&beacon, 1, true);
	if (R_FAILED(result))
	{
		snprintf(send_status, sizeof(send_status), "Chunk %lu failed: 0x%08lX",
			(unsigned long)chunk_number, (unsigned long)result);
		return false;
	}

	for (size_t byte = 0; byte < chunk_size + 2; byte++)
	{
		for (u8 mask = 0x80; mask != 0; mask >>= 1)
		{
			u32 delay_ms = (frame[byte] & mask)
				? PULSE_ONE_DELAY_MS
				: PULSE_ZERO_DELAY_MS;
			svcSleepThread((s64)delay_ms * 1000000LL);
			result = iruSendData(&beacon, 1, true);
			if (R_FAILED(result))
			{
				snprintf(send_status, sizeof(send_status),
					"Chunk %lu failed: 0x%08lX",
					(unsigned long)chunk_number, (unsigned long)result);
				return false;
			}
		}
	}

	svcSleepThread((s64)PULSE_END_DELAY_MS * 1000000LL);
	return true;
}

static bool send_text(const char* message, size_t message_size)
{
	if (message == NULL || message_size == 0)
	{
		snprintf(send_status, sizeof(send_status), "Message is empty.");
		return false;
	}

	size_t chunk_count = message_size / TEXT_CHUNK_CHARACTERS +
		(message_size % TEXT_CHUNK_CHARACTERS != 0);
	size_t offset = 0;
	for (size_t chunk = 0; chunk < chunk_count; chunk++)
	{
		size_t chunk_size = message_size - offset;
		if (chunk_size > TEXT_CHUNK_CHARACTERS)
			chunk_size = TEXT_CHUNK_CHARACTERS;

		snprintf(send_status, sizeof(send_status), "Sending %lu/%lu; ~2 min",
			(unsigned long)(chunk + 1), (unsigned long)chunk_count);
		draw_keyboard(send_status);
		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();

		if (!send_text_chunk(message + offset, chunk_size, chunk + 1))
			return false;

		offset += chunk_size;
		if (chunk + 1 < chunk_count)
			svcSleepThread((s64)PULSE_CHUNK_PAUSE_MS * 1000000LL);
	}

	snprintf(send_status, sizeof(send_status), "Sent %lu chunk(s).",
		(unsigned long)chunk_count);
	return true;
}

int main(void)
{
	gfxInitDefault();
	consoleInit(GFX_BOTTOM, NULL);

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
		bool send_requested = (keys_down & KEY_Y) != 0;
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
			if (!append_selected_character())
				status = send_status;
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

		if (keys_down & KEY_TOUCH)
		{
			touchPosition touch;
			hidTouchRead(&touch);

			if (touch.py >= KEYBOARD_GRID_TOP &&
				touch.py < KEYBOARD_GRID_TOP +
					KEYBOARD_ROWS * KEYBOARD_KEY_HEIGHT &&
				touch.px >= KEYBOARD_GRID_LEFT &&
				touch.px < KEYBOARD_GRID_LEFT +
					KEYBOARD_COLUMNS * KEYBOARD_KEY_WIDTH)
			{
				int row = (touch.py - KEYBOARD_GRID_TOP) / KEYBOARD_KEY_HEIGHT;
				int column = (touch.px - KEYBOARD_GRID_LEFT) / KEYBOARD_KEY_WIDTH;
				selected_key = (size_t)(row * KEYBOARD_COLUMNS + column);
				if (!append_selected_character())
					status = send_status;
				keyboard_changed = true;
			}
			else if (touch.py >= KEYBOARD_ACTION_TOP)
			{
				if (touch.px < 107)
				{
					erase_last_character();
					keyboard_changed = true;
				}
				else if (touch.px < 214)
				{
					uppercase = !uppercase;
					keyboard_changed = true;
				}
				else
				{
					send_requested = true;
				}
			}
		}

		if (send_requested)
		{
			if (text_length == 0)
				status = "Type some text before sending.";
			else
			{
				send_text(text, text_length);
				status = send_status;
			}
			keyboard_changed = true;
		}

		if (keyboard_changed)
			draw_keyboard(status);

		gfxFlushBuffers();
		gfxSwapBuffers();
		gspWaitForVBlank();
	}

	iruExit();
	free(text);
	free(shared_memory);
	gfxExit();
	return 0;
}
