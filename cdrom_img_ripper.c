/**
 * cdrom image ripper.
 * 
 * author: okjh1
 * 
 * this project is licensed under CC-BY-SA-NC-4.0
 */

// i dont think this is endian safe so for now i would say it works only on little endian machines.
// todo: use the libs that i made that is used here once they are public.

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <stdlib.h>

#ifdef _WIN32
#include <direct.h>
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#include <time.h>
#endif

#define UO_ERRC char
#define UO_ERRC_NONE 0
#define UO_ERRC_1    1 << 1
#define UO_ERRC_2    2 << 1
#define UO_ERRC_3    3 << 1
#define UO_ERRC_4    4 << 1

#define UO_BOOL char
#define UO_TRUE 1
#define UO_FALSE 0

#define UO_UBYTE unsigned char
#define UO_UINT unsigned int
#define UO_USHORT unsigned short
#define UO_BYTE signed char
#define UO_INT signed int

#define CD_SECTOR_SIZE 2352

#define CD_REGULAR_USER_DATA_SIZE       2048
#define CD_MODE_2_FORM_2_USER_DATA_SIZE 2324

// This shall mean that there are no user data bytes.
// Thus the remaining bytes is set to a bunch of zeros.
#define CD_HEADER_MODE_0 0x00
// This shall mean that there are only 2048 user data bytes.
// Thus the user data is protected by EDC, ECC and CIRC.
#define CD_HEADER_MODE_1 0x01
// This shall mean that there are only 2324 user data bytes.
// Thus the user data is protected by CIRC only.
#define CD_HEADER_MODE_2 0x02

#define CD_FORM_NONE 0
#define CD_FORM_1    1
#define CD_FORM_2    2

#define CD_SYNC_FIELD_SIZE 12

// End of file
#define CD_SUB_HEADER_SUB_MODE_EOF 1 << 7
// Real-time sector
#define CD_SUB_HEADER_SUB_MODE_RT  1 << 6
// Form
#define CD_SUB_HEADER_SUB_MODE_F   1 << 5
// Trigger
#define CD_SUB_HEADER_SUB_MODE_T   1 << 4
// Data
#define CD_SUB_HEADER_SUB_MODE_D   1 << 3
// Audio
#define CD_SUB_HEADER_SUB_MODE_A   1 << 2
// Video
#define CD_SUB_HEADER_SUB_MODE_V   1 << 1
// End of record
#define CD_SUB_HEADER_SUB_MODE_EOR 1 << 0

// CINF = short for coding information
// EM   = short for empty. must always be 0
#define CD_SUB_HEADER_CINF_STERO       1 << 0
#define CD_SUB_HEADER_CINF_STERO_EM    1 << 1
#define CD_SUB_HEADER_CINF_SAMPRATE    1 << 2
#define CD_SUB_HEADER_CINF_SAMPRATE_EM 1 << 3
#define CD_SUB_HEADER_CINF_BITSSAMP    1 << 4
#define CD_SUB_HEADER_CINF_BITSSAMP_EM 1 << 5
#define CD_SUB_HEADER_CINF_EMPHASIS    1 << 6
#define CD_SUB_HEADER_CINF_RESERVED    1 << 7

#define ISO_NUM_OF_SYSTEM_USE_AREA_SECTORS 16

#define ISO_PRIMARY_VOLUME_DESCRIPTOR_ID        0x01
#define ISO_VOLUME_DESCRIPTOR_SET_TERMINATOR_ID 0xff

#define ISO_STANDARD_IDENTIFIER_SIZE 5

#define ISO_SECTOR_SIZE CD_REGULAR_USER_DATA_SIZE

#define ISO_GLOBAL_STANDARD_IDENTIFER "CD001"
#define ISO_GLOBAL_VERSION 1

#define ISO_DIRECTORY_RECORD_FILE_FLAG_EXISTENCE       1 << 0
#define ISO_DIRECTORY_RECORD_FILE_FLAG_DIRECTORY       1 << 1
#define ISO_DIRECTORY_RECORD_FILE_FLAG_ASSOCIATED_FILE 1 << 2
#define ISO_DIRECTORY_RECORD_FILE_FLAG_RECORD          1 << 3
#define ISO_DIRECTORY_RECORD_FILE_FLAG_PROTECTION      1 << 4
#define ISO_DIRECTORY_RECORD_FILE_FLAG_RESERVED_1      1 << 5
#define ISO_DIRECTORY_RECORD_FILE_FLAG_RESERVED_2      1 << 6
#define ISO_DIRECTORY_RECORD_FILE_FLAG_MULTI_EXTENT    1 << 7

#define ISO_DIRECTORY_HIERARCHY_IDENTIFIER_CURRENT_FID '\0'
#define ISO_DIRECTORY_HIERARCHY_IDENTIFIER_PARENT_FID  '\1'

#define D_MINUTE_IN_SECONDS 60
#define D_HOUR_IN_SECONDS   3600
#define D_DAY_IN_SECONDS    86400
#define D_MONTH_IN_SECONDS  2629743
#define D_YEAR_IN_SECONDS   31556926

#define ISO_MAX_DIRECTORY_IDENTIFIER_LENGTH 31

static UO_UBYTE CD_SYNCHRONIZATION_BYTES[CD_SYNC_FIELD_SIZE] = {0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 00};

char *_cdrom__last_error_msg = NULL;

struct uostd_file_stream_t
{
	UO_UBYTE *buffer;
	size_t size, read_offs;
};

struct uostd_linked_list_node_t
{
	void *value;
	size_t value_index;
	struct uostd_linked_list_node_t *next;
};

struct uostd_linked_list_t
{
	struct uostd_linked_list_node_t *head;
	struct uostd_linked_list_node_t *tail;
};

struct cd_sub_header_t
{
	UO_UBYTE interleaved_file_number;
	UO_UBYTE interleaved_channel_number;
	UO_UBYTE sub_mode;
	UO_UBYTE coding_information;
};

struct cd_msf_address_t
{
	UO_UBYTE min;
	UO_UBYTE sec;
	// 75th of the second
	UO_UBYTE frac;
};

struct cd_header_t
{
	UO_UBYTE sync[CD_SYNC_FIELD_SIZE];
	struct cd_msf_address_t sector_address;
	UO_UBYTE mode;
	struct cd_sub_header_t sub_header;
};

struct cd_sector_t
{
	UO_INT mode;
	UO_UBYTE form;
	struct uostd_file_stream_t user_data;
	struct cd_msf_address_t address;
	UO_UBYTE sub_mode;
};

// cdi=cdimage

static char *CDIGetLastError()
{
	return _cdrom__last_error_msg;
}

struct iso_descriptor_header_t
{
	UO_UBYTE type;
	UO_UBYTE standard_identifier[ISO_STANDARD_IDENTIFIER_SIZE];
	UO_UBYTE version;
};

struct iso_time_t
{
	UO_UINT year;
	UO_UBYTE month;
	UO_UBYTE day;
	UO_UBYTE hour;
	UO_UBYTE minute;
	UO_UBYTE second;
	UO_BYTE greenwich_offset;
};

struct iso_directory_record_t
{
	UO_UBYTE record_length;
	UO_UBYTE xa_record_length;
	UO_UINT location_of_extent;
	UO_UINT data_length;
	struct iso_time_t recording_time;
	UO_UBYTE file_flags;
	UO_UBYTE file_unit_size;
	UO_UBYTE interleave_gap_size;
	UO_USHORT volume_sequence_number;
	UO_UBYTE length_of_file_identifier;
	char file_identifier[0xff];
	size_t system_use_size;
	UO_UBYTE *system_use; // allocated if there is system use
};

struct iso_path_table_record_t
{
	UO_UBYTE length_of_directory_identifier;
	UO_UBYTE xa_record_length;
	UO_UINT location_of_extent;
	UO_USHORT parent_directory_number;
	char directory_identifier[0xff];

	UO_UBYTE record_length;
};

struct iso_primary_volume_descriptor_t
{
	struct iso_descriptor_header_t header;
	char system_identifier[32+1]; // + null terminator
	char volume_identifier[32+1];
	UO_UINT volume_space_size;
	UO_USHORT volume_set_size;
	UO_USHORT volume_sequence_number;
	UO_USHORT logical_block_size;
	UO_UINT path_table_size;
	UO_UINT path_table_type_l_location_of_occurence;
	UO_UINT path_table_type_l_location_of_optional_occurence;
	UO_UINT path_table_type_m_location_of_occurence;
	UO_UINT path_table_type_m_location_of_optional_occurence;
	struct iso_directory_record_t root_directory;
	char volume_set_identifier[128+1];
	char publisher_identifier[128+1];
	char data_preparer_identifier[128+1];
	char application_identifier[128+1];
	char copyright_file_identifier[37+1];
	char abstract_file_identifier[37+1];
	char bibliographic_file_identifier[37+1];
	struct iso_time_t volume_creation_time;
	struct iso_time_t volume_modification_time;
	struct iso_time_t volume_expiration_time;
	struct iso_time_t volume_effective_time;
	UO_UBYTE file_structure_version;
	UO_UBYTE application_use[512];
};

struct iso_volume_descriptor_set_terminator_t
{
	struct iso_descriptor_header_t header;
};

struct iso_directory_hierarchy_identifier_t
{
	struct iso_directory_record_t parent;
	struct iso_directory_record_t current;
};

struct iso_fs_value_t
{
	UO_BOOL is_directory;
	char name[0x80];
	struct iso_time_t record_time;
	union {
		struct uostd_file_stream_t file_data;
		struct uostd_linked_list_t sub_fs;
	} body;
};

static void FSCreate(struct uostd_file_stream_t *fs)
{
	fs->buffer = NULL;
	fs->size = fs->read_offs = 0;
}

static UO_BOOL FSFromBinFile(struct uostd_file_stream_t *fs, const char *filename)
{
	FILE *fd = fopen(filename, "rb");
	if (!fd) {
		return UO_FALSE;
	}
	(void)fseek(fd, 0, SEEK_END);
	fs->size = (size_t)ftell(fd);
	(void)fseek(fd, 0, SEEK_SET);
	fs->buffer = (UO_UBYTE *)malloc(fs->size);
	if (fread(fs->buffer, 1, fs->size, fd) < 1) {
		(void)fclose(fd);
		return UO_FALSE;
	}
	(void)fclose(fd);
	return UO_TRUE;
}

static UO_BOOL FSOutputToBinFile(struct uostd_file_stream_t *fs, const char *filename)
{
	FILE *fd = fopen(filename, "wb");
	if (!fd) {
		return UO_FALSE;
	}
	if (fwrite(fs->buffer, sizeof(UO_UBYTE), fs->size, fd) < 1) {
		(void)fclose(fd);
		return UO_FALSE;
	}
	(void)fclose(fd);
	return UO_TRUE;
}

static void FSReadBytes(struct uostd_file_stream_t *fs, UO_UBYTE *bytes, size_t size)
{
	(void)memcpy(bytes, fs->buffer + fs->read_offs, size);
	fs->read_offs += size;
}

static void FSReadBytesInEndian(struct uostd_file_stream_t *fs, UO_UBYTE *bytes, UO_UBYTE size, UO_BOOL le)
{
	for (UO_UBYTE i = 0; i < size; ++i) {
		bytes[le ? i : size - i - 1] = fs->buffer[fs->read_offs++];
	}
}

static void FSReadUByte(struct uostd_file_stream_t *fs, UO_UBYTE *value)
{
	*value = fs->buffer[fs->read_offs++];
}

static void FSReadByte(struct uostd_file_stream_t *fs, UO_BYTE *value)
{
	FSReadUByte(fs, (UO_UBYTE *)value);
}

static void FSDestroy(struct uostd_file_stream_t *fs)
{
	if (fs->buffer) {
		free(fs->buffer);
		fs->buffer = NULL;
	}
	fs->size = fs->read_offs = 0;
}

static UO_BOOL FSEof(struct uostd_file_stream_t *fs, size_t num)
{
	return (fs->size - (fs->read_offs + num)) < 1;
}

static void LLCreate(struct uostd_linked_list_t *ll)
{
	ll->head = NULL;
	ll->tail = NULL;
}

static void LLPushBack(struct uostd_linked_list_t *ll, void *value, size_t value_index)
{
	struct uostd_linked_list_node_t *node = (struct uostd_linked_list_node_t *)malloc(sizeof(struct uostd_linked_list_node_t));
	node->value = value;
	node->value_index = value_index;
	node->next = NULL;
	if (ll->head == NULL) {
		ll->head = node;
		ll->tail = ll->head;
	} else {
		ll->tail->next = node;
		ll->tail = ll->tail->next;
	}
}

static void LLPushBackCpy(struct uostd_linked_list_t *ll, void *value, size_t value_index, size_t value_size)
{
	void *rl_value = malloc(value_size);
	(void)memcpy(rl_value, value, value_size);
	LLPushBack(ll, rl_value, value_index);
}

static UO_BOOL LLGetFromIndex(struct uostd_linked_list_t *ll, size_t index, void *ptr)
{
	if (!ll->head) {
		return UO_FALSE;
	}
	for (struct uostd_linked_list_node_t *curr = ll->head; curr != NULL; curr = curr->next) {
		if (curr->value_index == index) {
			ptr = curr;
			return UO_TRUE;
		}
	}
	return UO_FALSE;
}

static UO_BOOL LLDestroy(struct uostd_linked_list_t *ll)
{
	if (!ll->head) {
		return UO_FALSE;
	}
	for (struct uostd_linked_list_node_t *curr = ll->head, *next = NULL; curr != NULL; curr = next) {
		next = curr->next;
		if (curr->value) {
			free(curr->value);
			curr->value = NULL;
		}
		free(curr);
	}
	ll->head = NULL;
	ll->tail = NULL;
	return UO_TRUE;
}

static UO_BOOL LLIsEmpty(struct uostd_linked_list_t *ll)
{
	return ll->head == NULL || ll->tail == NULL;
}

static void CDIReadSubHeader(struct uostd_file_stream_t *fs, struct cd_sub_header_t *sub_header)
{
	FSReadUByte(fs, &sub_header->interleaved_file_number);
	FSReadUByte(fs, &sub_header->interleaved_channel_number);
	FSReadUByte(fs, &sub_header->sub_mode);
	FSReadUByte(fs, &sub_header->coding_information);
	fs->read_offs += sizeof(struct cd_sub_header_t);
}

static void CDIReadHeader(struct uostd_file_stream_t *fs, struct cd_header_t *header)
{
	FSReadBytesInEndian(fs, header->sync, CD_SYNC_FIELD_SIZE, UO_FALSE);
	FSReadBytesInEndian(fs, (UO_UBYTE *)&header->sector_address, sizeof(struct cd_msf_address_t), UO_FALSE);
	FSReadUByte(fs, &header->mode);
}

static void CDIReadContinueXaHeader(struct uostd_file_stream_t *fs, struct cd_header_t *header)
{
	CDIReadSubHeader(fs, &header->sub_header);
}

// the sector fs must be destroyed once the sector has no use.
static UO_BOOL CDIReadSector(struct uostd_file_stream_t *fs, struct cd_sector_t *sector)
{ // shouldnt allocate or anything for mODE 0 but too lazy to do everything that i need to do with it.
	struct cd_header_t cd_header;
	CDIReadHeader(fs, &cd_header);
	if (memcmp(cd_header.sync, CD_SYNCHRONIZATION_BYTES, CD_SYNC_FIELD_SIZE)) {
		_cdrom__last_error_msg = "invalid cd synchronization bytes.";
		return UO_FALSE;
	}

	size_t user_data_offs = fs->read_offs;
	sector->user_data.read_offs = 0;

	sector->mode = cd_header.mode;
	sector->form = CD_FORM_NONE;

	switch (cd_header.mode) {
		case CD_HEADER_MODE_0:
			sector->user_data.size = CD_SECTOR_SIZE - fs->read_offs;
			fs->read_offs += sector->user_data.size;
		break;
		case CD_HEADER_MODE_1:
			sector->user_data.size = CD_REGULAR_USER_DATA_SIZE;
			fs->read_offs += sector->user_data.size;
			// error detection + reserved + error correction (unsupported for now)
			fs->read_offs += sizeof(UO_UINT) + 8 + 276;
		break;
		case CD_HEADER_MODE_2:
			CDIReadContinueXaHeader(fs, &cd_header);
			user_data_offs = fs->read_offs;

			if (cd_header.sub_header.sub_mode & CD_SUB_HEADER_SUB_MODE_F) {
				sector->mode = CD_FORM_2;
				sector->user_data.size = CD_MODE_2_FORM_2_USER_DATA_SIZE;
				fs->read_offs += sector->user_data.size;
				// checksum
				fs->read_offs += sizeof(UO_UINT);
			} else {
				sector->form = CD_FORM_1;
				sector->user_data.size = CD_REGULAR_USER_DATA_SIZE;
				fs->read_offs += sector->user_data.size;
				// error correction stuff (unsupported for now)
				fs->read_offs += sizeof(UO_UINT) + 276;
			}
		break;
	}
	sector->user_data.buffer = (UO_UBYTE *)malloc(sector->user_data.size);
	(void)memcpy(sector->user_data.buffer, fs->buffer + user_data_offs, sector->user_data.size);

	sector->address = cd_header.sector_address;
	sector->sub_mode = cd_header.sub_header.sub_mode;
	return UO_TRUE;
}

static UO_BOOL CDIReadSectorForm1(struct uostd_file_stream_t *fs, struct cd_sector_t *sector)
{
	if (!CDIReadSector(fs, sector)) {
		return UO_FALSE;
	}
	// some images that was probably made through normal iso writers use mode 1.
	if (sector->form != CD_FORM_1 && (sector->form != CD_FORM_NONE && sector->mode != CD_HEADER_MODE_1)) {
		_cdrom__last_error_msg = "unable to read cd header at data where form 1 / mode 1 was expected.";
		return UO_FALSE;
	}
	return UO_TRUE;
}

// sector number should start from 1 not 0
static size_t CDIGetNumOfBytesInSector(size_t sector_number)
{
	return CD_SECTOR_SIZE * sector_number;
}

static UO_BOOL CDIReadSkipSectors(struct uostd_file_stream_t *fs, size_t num_to_skip)
{
	if (!num_to_skip) {
		_cdrom__last_error_msg = "no number to skip specified.";
		return UO_FALSE;
	}
	size_t num_of_bytes = CDIGetNumOfBytesInSector(num_to_skip);
	if (FSEof(fs, num_of_bytes)) {
		_cdrom__last_error_msg = "no bytes left to skip to.";
		return UO_FALSE;
	}
	fs->read_offs += num_of_bytes;
	return UO_TRUE;
}

static UO_BOOL CDIPeekSyncField(struct uostd_file_stream_t *fs)
{
	UO_UBYTE sync[CD_SYNC_FIELD_SIZE];
	FSReadBytesInEndian(fs, sync, CD_SYNC_FIELD_SIZE, UO_FALSE);
	fs->read_offs -= CD_SYNC_FIELD_SIZE;
	return memcmp(sync, CD_SYNCHRONIZATION_BYTES, CD_SYNC_FIELD_SIZE) == 0;
}

static size_t CDIGetNumOfBytesPerArea(size_t area_size)
{
    float eq = ((float)area_size) / (float)CD_SECTOR_SIZE;
    float eq_no_frac = (float)(UO_UINT)eq;
    if (eq == eq_no_frac) {
        return CD_SECTOR_SIZE;
    }
    eq = ((float)area_size) / (float)CD_REGULAR_USER_DATA_SIZE;
    eq_no_frac = (float)(UO_UINT)eq;
	if (eq == eq_no_frac) {
		return CD_REGULAR_USER_DATA_SIZE;
	}
    return (size_t)-1;
}

// logical sectors are numbered starting from 0
static size_t CDIGetNumOfSectorsRead(struct uostd_file_stream_t *fs)
{
	return (size_t)(fs->read_offs / CD_SECTOR_SIZE) - 1;
}

// i thought of an easier way in the past but i forgot what it was.
static UO_BOOL CDIReadDataFromArea(struct uostd_file_stream_t *fs, struct uostd_file_stream_t *output_fs, size_t area_size)
{ // if the area size < sector.user_data.size then it sets the sector.uer_data.size to the area_size, because < a user_data size is the last data to read.
	size_t num_of_bytes_per_area = CDIGetNumOfBytesPerArea(area_size);
	output_fs->size = area_size;
	if (num_of_bytes_per_area == -1) {
		num_of_bytes_per_area = CD_REGULAR_USER_DATA_SIZE;
		if (area_size > num_of_bytes_per_area) {
			output_fs->size = (((size_t)ceil(area_size / num_of_bytes_per_area)) * num_of_bytes_per_area) + num_of_bytes_per_area;
		} else {
			output_fs->size = num_of_bytes_per_area;
		}
	}
	output_fs->buffer = (UO_UBYTE *)malloc(output_fs->size);
	if (CDIPeekSyncField(fs)) {
		for (size_t i = 0, num = 1; i < output_fs->size; i += num_of_bytes_per_area, ++num) {
			struct cd_sector_t sector;
			(void)CDIReadSector(fs, &sector);
			if (sector.sub_mode & CD_SUB_HEADER_SUB_MODE_V || sector.sub_mode & CD_SUB_HEADER_SUB_MODE_A) {
				if (area_size < sector.user_data.size) {
					area_size += sector.user_data.size;
				}
				fs->read_offs -= CDIGetNumOfBytesInSector(num);
				FSDestroy(&sector.user_data);
				goto raw_read;
			}
			if (sector.sub_mode & CD_SUB_HEADER_SUB_MODE_D) {
				FSReadBytes(&sector.user_data, output_fs->buffer + i, sector.user_data.size);
			}
			FSDestroy(&sector.user_data);
		}
		return UO_TRUE;
	}
	raw_read:
	output_fs->size = CDIGetNumOfBytesInSector(area_size / num_of_bytes_per_area);
	if (output_fs->size < 1) {
		_cdrom__last_error_msg = "remade area size into an invalid area size.";
		FSDestroy(output_fs);
		return UO_FALSE;
	}
	output_fs->buffer = (UO_UBYTE *)realloc(output_fs->buffer, output_fs->size);
	FSReadBytes(fs, output_fs->buffer, output_fs->size);
	return UO_TRUE;
}

// if location of extent is greater than the location of extent then it increments until that
static UO_BOOL CDIReadSectorFromLocationOfExtent(struct uostd_file_stream_t *fs, struct cd_sector_t *sector, size_t location_of_extent)
{
	size_t num_of_sectors_read = CDIGetNumOfSectorsRead(fs),
		diff = location_of_extent - num_of_sectors_read;
	if (diff < 1) {
		// not tested
		for (size_t i = 0, num = 1; i <= num_of_sectors_read; ++i, num = i + 1) {
			if (num == location_of_extent) {
				size_t old_offs = fs->read_offs;
				fs->read_offs = CDIGetNumOfBytesInSector(num);
				UO_BOOL b = CDIReadSector(fs, sector);
				fs->read_offs = old_offs;
				return b;
			}
		}
		return UO_FALSE;
	} else if (diff > 1) {
		if (!CDIReadSkipSectors(fs, diff - 1)) {
			return UO_FALSE;
		}
	}
	return CDIReadSector(fs, sector);
}

static UO_BOOL CDIReadDataAsCpyFromLocationOfExtent(struct uostd_file_stream_t *fs, struct uostd_file_stream_t *output_fs, size_t location_of_extent, size_t area_size)
{
	size_t num_of_sectors_read = CDIGetNumOfSectorsRead(fs),
		diff = location_of_extent - num_of_sectors_read,
		old_offs = fs->read_offs;
	UO_BOOL b;
	if (diff < 1) {
		// todo: maybe do this later
		_cdrom__last_error_msg = "impossible condition reached.";
		return UO_FALSE;
	} else if (diff > 1) {
		if (!CDIReadSkipSectors(fs, diff - 1)) {
			return UO_FALSE;
		}
	}
	b = CDIReadDataFromArea(fs, output_fs, area_size);
	fs->read_offs = old_offs;
	return b;
}

void IsoGetFilenameParts(char *str, UO_UINT *version, char *filename)
{
	char *src = strtok(filename, ";");
	(void)strcpy(str, src);
	if (src && version) {
		*version = atoi(filename + strlen(src) + 1); // + 1 for the ';'
	}
}

// nt=null terminated
void IsoFSReadNTBytes(struct uostd_file_stream_t *fs, UO_UBYTE *bytes, UO_UINT num_of_bytes)
{
	FSReadBytes(fs, bytes, num_of_bytes - 1);
	bytes[num_of_bytes] = '\0';
}

// TRUE = 832
// FALSE = 833
void IsoFSRead83No4(struct uostd_file_stream_t *fs, UO_UINT *value, UO_BOOL le)
{
	FSReadBytesInEndian(fs, (UO_UBYTE *)value, sizeof(UO_UINT), le);
}

void IsoFSRead834(struct uostd_file_stream_t *fs, UO_UINT *value)
{
	IsoFSRead83No4(fs, value, UO_TRUE);
	fs->read_offs += sizeof(UO_UINT);
}

// TRUE = 822
// FALSE = 823
void IsoFSRead82No4(struct uostd_file_stream_t *fs, UO_USHORT *value, UO_BOOL le)
{
	FSReadBytesInEndian(fs, (UO_UBYTE *)value, sizeof(UO_USHORT), le);
}

void IsoFSRead824(struct uostd_file_stream_t *fs, UO_USHORT *value)
{
	IsoFSRead82No4(fs, value, UO_TRUE);
	fs->read_offs += sizeof(UO_USHORT);
}

void IsoFSSkipSectorRemainingBytes(struct uostd_file_stream_t *fs)
{
	fs->read_offs += ISO_SECTOR_SIZE - fs->read_offs;
}

void IsoReadDescriptorHeader(struct uostd_file_stream_t *fs, struct iso_descriptor_header_t *header)
{
	FSReadBytes(fs, (UO_UBYTE *)header, sizeof(struct iso_descriptor_header_t));
}

UO_BOOL IsoIsHeaderValid(struct iso_descriptor_header_t *header, UO_UINT descriptor_type)
{
	return (header->type == descriptor_type) &&
		!memcmp(header->standard_identifier, ISO_GLOBAL_STANDARD_IDENTIFER, ISO_STANDARD_IDENTIFIER_SIZE) &&
		(header->version == ISO_GLOBAL_VERSION);
}

void IsoFSReadDirectoryTime(struct uostd_file_stream_t *fs, struct iso_time_t *time)
{
	UO_UBYTE year;
	FSReadUByte(fs, &year);
	time->year = 1900 + year;
	FSReadUByte(fs, &time->month);
	FSReadUByte(fs, &time->day);
	FSReadUByte(fs, &time->hour);
	FSReadUByte(fs, &time->minute);
	FSReadUByte(fs, &time->second);
	FSReadByte(fs, &time->greenwich_offset);
}

void IsoFSReadPrimaryTime(struct uostd_file_stream_t *fs, struct iso_time_t *time)
{
	UO_UINT year;
	UO_USHORT month, day, hour,
			minute, second;
	UO_BYTE greenwich_offset;
	FSReadBytesInEndian(fs, (UO_UBYTE *)&year, sizeof(UO_UINT), UO_TRUE);
	FSReadBytesInEndian(fs, (UO_UBYTE *)&month, sizeof(UO_USHORT), UO_TRUE);
	FSReadBytesInEndian(fs, (UO_UBYTE *)&day, sizeof(UO_USHORT), UO_TRUE);
	FSReadBytesInEndian(fs, (UO_UBYTE *)&hour, sizeof(UO_USHORT), UO_TRUE);
	FSReadBytesInEndian(fs, (UO_UBYTE *)&minute, sizeof(UO_USHORT), UO_TRUE);
	FSReadBytesInEndian(fs, (UO_UBYTE *)&second, sizeof(UO_USHORT), UO_TRUE);
	fs->read_offs += sizeof(UO_USHORT); // hundredths of a second
	FSReadByte(fs, &greenwich_offset);

	if ((D_YEAR_IN_SECONDS - year) > 9999) {
		time->year = (UO_UINT)((1970 + (year / D_YEAR_IN_SECONDS)) % 10000);
		time->month = (UO_UBYTE)(1 + ((month / D_MONTH_IN_SECONDS) % 12));
		time->day = (UO_UBYTE)(1 + ((day / D_DAY_IN_SECONDS) % 31));
		time->hour = (UO_UBYTE)(1 + ((hour / D_HOUR_IN_SECONDS) % 60));
		time->minute = (UO_UBYTE)((minute / D_MINUTE_IN_SECONDS) % 60);
		time->second = (UO_UBYTE)(second % 60);
	} else {
		time->year = year;
		time->month = (UO_UBYTE)month;
		time->day = (UO_UBYTE)day;
		time->hour = (UO_UBYTE)hour;
		time->minute = (UO_UBYTE)minute;
		time->second = (UO_UBYTE)second;
	}
}

UO_BOOL IsoFSReadDirectoryRecord(struct uostd_file_stream_t *fs, struct iso_directory_record_t *record)
{
	size_t old_offs = fs->read_offs;
	FSReadUByte(fs, &record->record_length);
	if (!record->record_length) {
		return UO_FALSE;
	}
	FSReadUByte(fs, &record->xa_record_length);
	IsoFSRead834(fs, &record->location_of_extent);
	IsoFSRead834(fs, &record->data_length);
	IsoFSReadDirectoryTime(fs, &record->recording_time);
	FSReadUByte(fs, &record->file_flags);
	FSReadUByte(fs, &record->file_unit_size);
	FSReadUByte(fs, &record->interleave_gap_size);
	IsoFSRead824(fs, &record->volume_sequence_number);
	FSReadUByte(fs, &record->length_of_file_identifier);
	IsoFSReadNTBytes(fs, (UO_UBYTE *)record->file_identifier, record->length_of_file_identifier + 1);
	if (!(record->length_of_file_identifier & 1)) {
		fs->read_offs += sizeof(UO_UBYTE); // padding
	}
	record->system_use_size = record->record_length - (fs->read_offs - old_offs);
	if (record->system_use_size > 0) {
		record->system_use = (UO_UBYTE *)malloc(record->system_use_size);
		FSReadBytes(fs, (UO_UBYTE *)record->system_use, record->system_use_size);
	} else {
		record->system_use = NULL;
	}
	return UO_TRUE;
}

void IsoFSReadPathTableRecord(struct uostd_file_stream_t *fs, struct iso_path_table_record_t *record, UO_BOOL type_l)
{
	size_t old_offs = fs->read_offs;
	FSReadUByte(fs, &record->length_of_directory_identifier);
	FSReadUByte(fs, &record->xa_record_length);
	IsoFSRead83No4(fs, &record->location_of_extent, type_l);
	IsoFSRead82No4(fs, &record->parent_directory_number, type_l);
	IsoFSReadNTBytes(fs, (UO_UBYTE *)record->directory_identifier, record->length_of_directory_identifier + 1);
	if (record->length_of_directory_identifier & 1) {
		fs->read_offs += sizeof(UO_UBYTE); // padding
	}
	record->record_length = (UO_UBYTE)(fs->read_offs - old_offs);
}

void IsoReadPrimaryVolumeDescriptor(struct uostd_file_stream_t *fs, struct iso_primary_volume_descriptor_t *primary)
{
	IsoReadDescriptorHeader(fs, &primary->header);
	fs->read_offs += sizeof(UO_UBYTE); // unused
	IsoFSReadNTBytes(fs, (UO_UBYTE *)&primary->system_identifier, sizeof(primary->system_identifier));
	IsoFSReadNTBytes(fs, (UO_UBYTE *)&primary->volume_identifier, sizeof(primary->volume_identifier));
	fs->read_offs += sizeof(UO_UBYTE) << 3; // unused
	IsoFSRead834(fs, &primary->volume_space_size);
	fs->read_offs += sizeof(UO_UBYTE) << 5; // unused
	IsoFSRead824(fs, &primary->volume_set_size);
	IsoFSRead824(fs, &primary->volume_sequence_number);
	IsoFSRead824(fs, &primary->logical_block_size);
	IsoFSRead834(fs, &primary->path_table_size);
	IsoFSRead83No4(fs, &primary->path_table_type_l_location_of_occurence, UO_TRUE);
	IsoFSRead83No4(fs, &primary->path_table_type_l_location_of_optional_occurence, UO_TRUE);
	IsoFSRead83No4(fs, &primary->path_table_type_m_location_of_occurence, UO_FALSE);
	IsoFSRead83No4(fs, &primary->path_table_type_m_location_of_optional_occurence, UO_FALSE);
	IsoFSReadDirectoryRecord(fs, &primary->root_directory);
	IsoFSReadNTBytes(fs, (UO_UBYTE *)primary->volume_set_identifier, sizeof(primary->volume_set_identifier));
	IsoFSReadNTBytes(fs, (UO_UBYTE *)primary->publisher_identifier, sizeof(primary->publisher_identifier));
	IsoFSReadNTBytes(fs, (UO_UBYTE *)primary->data_preparer_identifier, sizeof(primary->data_preparer_identifier));
	IsoFSReadNTBytes(fs, (UO_UBYTE *)primary->application_identifier, sizeof(primary->application_identifier));
	IsoFSReadNTBytes(fs, (UO_UBYTE *)primary->copyright_file_identifier, sizeof(primary->copyright_file_identifier));
	IsoFSReadNTBytes(fs, (UO_UBYTE *)primary->abstract_file_identifier, sizeof(primary->abstract_file_identifier));
	IsoFSReadNTBytes(fs, (UO_UBYTE *)primary->bibliographic_file_identifier, sizeof(primary->bibliographic_file_identifier));
	IsoFSReadPrimaryTime(fs, &primary->volume_creation_time);
	IsoFSReadPrimaryTime(fs, &primary->volume_modification_time);
	IsoFSReadPrimaryTime(fs, &primary->volume_expiration_time);
	IsoFSReadPrimaryTime(fs, &primary->volume_effective_time);
	FSReadUByte(fs, &primary->file_structure_version);
	fs->read_offs += sizeof(UO_UBYTE); // reserved
	FSReadBytes(fs, primary->application_use, sizeof(primary->application_use));
	IsoFSSkipSectorRemainingBytes(fs); // reserved
}

void IsoReadVolumeDescriptorSetTerminator(struct uostd_file_stream_t *fs, struct iso_volume_descriptor_set_terminator_t *terminator)
{
	IsoReadDescriptorHeader(fs, &terminator->header);
	IsoFSSkipSectorRemainingBytes(fs); // reserved
}

UO_BOOL IsoReadDirectoryHierarchyIdentifier(struct uostd_file_stream_t *fs, struct iso_directory_hierarchy_identifier_t *dir)
{
	IsoFSReadDirectoryRecord(fs, &dir->current);
	IsoFSReadDirectoryRecord(fs, &dir->parent);
	return dir->current.file_identifier[0] == ISO_DIRECTORY_HIERARCHY_IDENTIFIER_CURRENT_FID || dir->parent.file_identifier[0] == ISO_DIRECTORY_HIERARCHY_IDENTIFIER_PARENT_FID;
}

// incmp=incomplete
void IsoIncmpDestoryDirectoryRecord(struct iso_directory_record_t *record)
{
	if (record->system_use) {
		free(record->system_use);
	}
}

void IsoClearDirectoryHierarchyDir(struct iso_directory_hierarchy_identifier_t *dir)
{
	IsoIncmpDestoryDirectoryRecord(&dir->current);
	IsoIncmpDestoryDirectoryRecord(&dir->parent);
	(void)memset(dir, 0, sizeof(struct iso_directory_hierarchy_identifier_t));
}

size_t IsoGetDirectoryHierarchyDirEntireLen(struct iso_directory_hierarchy_identifier_t *dir)
{
	return dir->current.record_length + dir->parent.record_length;
}

UO_BOOL IsoReadDirectoriesIntoLL(struct uostd_file_stream_t *fs, struct uostd_linked_list_t *ll, UO_UINT root_directory_location_of_extent)
{
	struct cd_sector_t sector;
	if (!CDIReadSectorFromLocationOfExtent(fs, &sector, root_directory_location_of_extent)) {
		(void)printf("unable to read root directory location.\n");
		return UO_FALSE;
	}
	struct iso_directory_hierarchy_identifier_t dh_dir;
	if (!IsoReadDirectoryHierarchyIdentifier(&sector.user_data, &dh_dir)) {
		(void)printf("unable to read directory hierarchy identifier.\n");
		FSDestroy(&sector.user_data);
		return UO_FALSE;
	}
	size_t idx = sector.user_data.read_offs;
	struct iso_directory_record_t dir_record;
	while (idx < sector.user_data.size) {
		(void)memset(&dir_record, 0, sizeof(struct iso_directory_record_t));
		if (!IsoFSReadDirectoryRecord(&sector.user_data, &dir_record)) // no more records to read in current sector.
			break;
		struct iso_fs_value_t fs_value;
		(void)strcpy(fs_value.name, dir_record.file_identifier);
		fs_value.record_time = dir_record.recording_time;
		if (dir_record.file_flags & ISO_DIRECTORY_RECORD_FILE_FLAG_DIRECTORY) {
			if (strlen(dir_record.file_identifier) > ISO_MAX_DIRECTORY_IDENTIFIER_LENGTH) {
				(void)printf("invalid directory identifier.\n");
				destroy_all_allocated:
				IsoIncmpDestoryDirectoryRecord(&dir_record);
				IsoClearDirectoryHierarchyDir(&dh_dir);
				FSDestroy(&sector.user_data);
				return UO_FALSE;
			}
			fs_value.is_directory = UO_TRUE;
			LLCreate(&fs_value.body.sub_fs);
			if (!IsoReadDirectoriesIntoLL(fs, &fs_value.body.sub_fs, dir_record.location_of_extent)) {
				printf("unable to read sub fs directory record.\n");
				return UO_FALSE;
			}
		} else {
			fs_value.is_directory = UO_FALSE;
			FSCreate(&fs_value.body.file_data);
			if (!CDIReadDataAsCpyFromLocationOfExtent(fs, &fs_value.body.file_data, dir_record.location_of_extent, dir_record.data_length)) {
				printf("unable to read file data.\n");
				goto destroy_all_allocated;
			}
		}
		LLPushBackCpy(ll, &fs_value, idx, sizeof(struct iso_fs_value_t));
		idx += dir_record.record_length;
		IsoIncmpDestoryDirectoryRecord(&dir_record);
	}
	IsoClearDirectoryHierarchyDir(&dh_dir);
	FSDestroy(&sector.user_data);
	return UO_TRUE;
}

UO_BOOL IsoDirsLLDestroy(struct uostd_linked_list_t *ll)
{
	for (struct uostd_linked_list_node_t *curr = ll->head; curr != NULL; curr = curr->next) {
		struct iso_fs_value_t *fs_value = (struct iso_fs_value_t *)curr->value;
		if (fs_value->is_directory) {
			(void)IsoDirsLLDestroy(&fs_value->body.sub_fs);
		} else {
			FSDestroy(&fs_value->body.file_data);
		}
	}
	return LLDestroy(ll);
}

UO_BOOL cmkdir(const char *path)
{
#ifdef _WIN32
	return !_mkdir(path);
#else
	return !mkdir(path, 0777);
#endif
}

UO_UINT convertMdayToWday(UO_UBYTE day, UO_UBYTE month, UO_UINT year)
{
	return ((day + month + year) % 7) - 1;
}

// change file creation time to something else
UO_BOOL ccfct(const char *path, UO_BOOL is_file, UO_UBYTE second, UO_UBYTE minute, UO_UBYTE hour, UO_UBYTE day, UO_UBYTE month, UO_UINT year)
{
#ifdef _WIN32
	HANDLE *h = CreateFileA(path, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, is_file ? FILE_ATTRIBUTE_NORMAL : FILE_FLAG_BACKUP_SEMANTICS, NULL);
	if (h == INVALID_HANDLE_VALUE) {
		return UO_FALSE;
	}
	SYSTEMTIME sys_time = {0};
	sys_time.wYear = (WORD)year;
	sys_time.wMonth = (WORD)month;
	sys_time.wDay = (WORD)day;
	sys_time.wDayOfWeek = (WORD)convertMdayToWday(day, month, year);
	sys_time.wHour = (WORD)hour;
	sys_time.wMinute = (WORD)minute;
	sys_time.wSecond = (WORD)second;
	sys_time.wMilliseconds = (WORD)(second / 1000);
	FILETIME ftime;
	UO_BOOL b = UO_TRUE;
	b &= SystemTimeToFileTime(&sys_time, &ftime);
	b &= SetFileTime(h, &ftime, &ftime, &ftime);
	b &= CloseHandle(h);
	return b;
#else
	struct tm time = {0};
	time.tm_sec = (UO_INT)second;
	time.tm_min = (UO_INT)minute;
	time.tm_hour = (UO_INT)hour;
	time.tm_mday = (UO_INT)day;
	time.tm_mon = (UO_INT)month;
	time.tm_year = (UO_INT)(year - 1900);
	time.tm_wday = convertMdayToWday(day, month, year);
	time.tm_yday = time.tm_isdst = 0;
	time_t real_time = mktime(&time);
	int fd = open(path, O_RDONLY, NULL);
	if (fd == -1) {
		return UO_FALSE;
	}
	struct timespec tspc;
	tspc.tv_sec = real_time;
	tspc.tv_nsec = 0;
	struct timespec tspcl[2];
	tspcl[0] = tspc;
	tspcl[1] = tspc;
	UO_BOOL b = !futimens(fd, tspcl);
	(void)close(fd);
	return b;
#endif
}

void path_join_1d(char *str1, char *str2, char *dest)
{
	size_t str1_len = strlen(str1);
	(void)strcpy(dest, str1);
	dest[str1_len] = '/';
	(void)strcpy(dest + str1_len + 1, str2);
}

void ExtractIsoData(struct uostd_linked_list_t *ll, char *output_dirname)
{
	for (struct uostd_linked_list_node_t *curr = ll->head; curr != NULL; curr = curr->next) {
		struct iso_fs_value_t *fs_value = (struct iso_fs_value_t *)curr->value;
		char str_path[512] = {0};
		if (fs_value->is_directory) {
			path_join_1d(output_dirname, fs_value->name, str_path);
			(void)cmkdir(str_path);
			(void)printf("created directory: %s\n", str_path);
			if (!LLIsEmpty(&fs_value->body.sub_fs)) {
				ExtractIsoData(&fs_value->body.sub_fs, str_path);
			}
			LLDestroy(&fs_value->body.sub_fs);
		} else {
			// useless for now
			// UO_UINT file_version;
			char str_name[0x80] = {0};
			IsoGetFilenameParts(str_name, /*&file_version*/NULL, fs_value->name);
			path_join_1d(output_dirname, str_name, str_path);
			FSOutputToBinFile(&fs_value->body.file_data, str_path);
			(void)printf("written file: %s\n", str_path);
			FSDestroy(&fs_value->body.file_data);
		}
		(void)ccfct(str_path, !fs_value->is_directory, fs_value->record_time.second, fs_value->record_time.minute, fs_value->record_time.hour, fs_value->record_time.day, fs_value->record_time.month, fs_value->record_time.year);
	}
}

UO_BOOL ExtractCdromBin(struct uostd_file_stream_t *fs, char *output_dirname)
{
	// skips system use area(maybe output it into a bin file for later usage by users if they find it useful).
	// it probably contains ps1 boot info or messages to output like copyright for games that is unnecessary.
	if (!CDIReadSkipSectors(fs, ISO_NUM_OF_SYSTEM_USE_AREA_SECTORS)) {
		(void)printf("unable to skip first 16 sectors due to: %s\n", CDIGetLastError());
		return UO_FALSE;
	}
	struct cd_sector_t sector;
	if (!CDIReadSectorForm1(fs, &sector)) {
		(void)printf("unable to read cd sector (1), %s\n", CDIGetLastError());
		return UO_FALSE;
	}
	// should probably loop until the set terminator was found but those 2 descriptors is what is currently supported.
	struct iso_primary_volume_descriptor_t primary = {0};
	IsoReadPrimaryVolumeDescriptor(&sector.user_data, &primary);
	if (!IsoIsHeaderValid(&primary.header, ISO_PRIMARY_VOLUME_DESCRIPTOR_ID)) {
		(void)printf("sector address: %d:%d:%d\n", sector.address.min, sector.address.sec, sector.address.frac);
		(void)printf("invalid file contents. (1), %s\n", CDIGetLastError());
		return UO_FALSE;
	}
	FSDestroy(&sector.user_data);

	if (!CDIReadSectorForm1(fs, &sector)) {
		(void)printf("unable to read cd sector. (2), %s\n", CDIGetLastError());
		return UO_FALSE;
	}
	struct iso_volume_descriptor_set_terminator_t set_terminator = {0};
	IsoReadVolumeDescriptorSetTerminator(&sector.user_data, &set_terminator);
	if (!IsoIsHeaderValid(&set_terminator.header, ISO_VOLUME_DESCRIPTOR_SET_TERMINATOR_ID)) {
		(void)printf("invalid file contents. (2), %s\n", CDIGetLastError());
		return UO_FALSE;
	}
	FSDestroy(&sector.user_data);

	(void)printf("binary file simple data:\n");
	(void)printf("system identifier: \"%s\"\n", primary.system_identifier);
	(void)printf("volume identifier: \"%s\"\n", primary.volume_identifier);
	(void)printf("volume set identifier: \"%s\"\n", primary.volume_set_identifier);
	(void)printf("publisher identifier = \"%s\"\n", primary.publisher_identifier);
	(void)printf("data preparer identifier: \"%s\"\n", primary.data_preparer_identifier);
	(void)printf("application identifier: \"%s\"\n", primary.application_identifier);
	(void)printf("copyright file identifier: \"%s\"\n", primary.copyright_file_identifier);

	if (primary.root_directory.record_length < 34) {
		(void)printf("invalid root directory record.\n");
		return UO_FALSE;
	}

	(void)printf("reading directories.\n");

	struct uostd_linked_list_t directories;
	LLCreate(&directories);

	UO_BOOL b = UO_TRUE;

	if (!IsoReadDirectoriesIntoLL(fs, &directories, primary.root_directory.location_of_extent)) {
		(void)printf("unable to read directories.\n");
		b = UO_FALSE;
		goto func_end;
	}

	(void)cmkdir(output_dirname);

	ExtractIsoData(&directories, output_dirname);

	func_end:
	(void)IsoDirsLLDestroy(&directories);
	IsoIncmpDestoryDirectoryRecord(&primary.root_directory);
	return b;
}

int main(int argc, char *argv[])
{
	(void)LLGetFromIndex;
	if (argc < 3) {
		(void)printf("usage: %s <bin filename> <output dirname>", argv[0]);
		return 1;
	}
	char *bin_filename = argv[1],
		*output_dirname = argv[2];
	struct uostd_file_stream_t fs;
	FSCreate(&fs);
	if (!FSFromBinFile(&fs, bin_filename)) {
		(void)printf("unable to read bin file\n");
		return 1;
	}
	(void)printf("bin file exists\n");
	(void)printf("bin file size: %zu\n", fs.size);
	float num_of_sectors = fs.size / CD_SECTOR_SIZE;
	if ((float)((UO_INT)num_of_sectors) != num_of_sectors) {
		(void)printf("detected invalid sectors.\n");
		return 1;
	}
	(void)printf("found %0.f sectors in the binary file\n", num_of_sectors);

	if (strlen(output_dirname) > 30) {
		(void)printf("dirname exceeds maximum allowed length.\n");
		return 1;
	}

	if (!ExtractCdromBin(&fs, output_dirname)) {
		(void)printf("unable to extract cdrom.\n");
		FSDestroy(&fs);
		return 1;
	} else {
		(void)printf("successfully extracted cdrom.\n");
	}
	FSDestroy(&fs);
	return 0;
}
