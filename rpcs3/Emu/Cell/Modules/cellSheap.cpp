#include "stdafx.h"
#include "Emu/Cell/PPUModule.h"
#include "Emu/Memory/vm_ptr.h"
#include "cellSync.h"

#include <bit>

LOG_CHANNEL(cellSheap);

// Return Codes
enum CellSheapError : u32
{
	CELL_SHEAP_ERROR_INVAL    = 0x80410302,
	CELL_SHEAP_ERROR_BUSY     = 0x8041030A,
	CELL_SHEAP_ERROR_FAULT    = 0x8041030D,
	CELL_SHEAP_ERROR_ALIGN    = 0x80410310,
	CELL_SHEAP_ERROR_SHORTAGE = 0x80410312,
};

template <>
void fmt_class_string<CellSheapError>::format(std::string& out, u64 arg)
{
	format_enum(out, arg, [](auto error)
	{
		switch (error)
		{
			STR_CASE(CELL_SHEAP_ERROR_INVAL);
			STR_CASE(CELL_SHEAP_ERROR_BUSY);
			STR_CASE(CELL_SHEAP_ERROR_FAULT);
			STR_CASE(CELL_SHEAP_ERROR_ALIGN);
			STR_CASE(CELL_SHEAP_ERROR_SHORTAGE);
		}

		return unknown;
	});
}

error_code cellSyncMutexInitialize(vm::ptr<CellSyncMutex> mutex);
error_code cellSyncBarrierInitialize(vm::ptr<CellSyncBarrier> barrier, u16 total_count);
error_code cellSyncRwmInitialize(vm::ptr<CellSyncRwm> rwm, vm::ptr<void> buffer, u32 buffer_size);
error_code cellSyncQueueInitialize(vm::ptr<CellSyncQueue> queue, vm::ptr<u8> buffer, u32 size, u32 depth);

// Shared heap header, shared with the SPU side of libsheap (accessed through DMA)
struct CellSheapHeader
{
	atomic_be_t<u32> lock;
	be_t<u32> reserved0;
	be_t<u64> self;
	be_t<u64> bitmap;
	be_t<u64> bitmap_size;
	be_t<u32> max_node;
	be_t<u32> reserved1;
	be_t<u64> base;
	be_t<u64> root_size;
	be_t<u64> buffer_size;
	be_t<u32> tag;
	be_t<u32> tag2;
	be_t<u64> key_table;
	be_t<u64> key_table_size;
};

CHECK_SIZE(CellSheapHeader, 0x58);

struct CellKeySheapObject
{
	be_t<u64> keysheap;
	be_t<u32> key;
	be_t<u32> reserved;
	be_t<u64> ea;
};

struct CellKeySheapBuffer
{
	be_t<u64> keysheap;
	be_t<u32> key;
	be_t<u32> reserved;
	be_t<u64> ea;
	be_t<u64> size;
};

using CellSheapKey = u32;

namespace
{
	constexpr u32 sheap_header_size = 0x80;
	constexpr u32 key_table_size = 0x800;
	constexpr u32 key_count = 0x100;

	enum : u32
	{
		NODE_FREE = 0,
		NODE_ALLOCATED = 1,
		NODE_PARTIAL = 2,
		NODE_FULL = 3,
	};

	constexpr u32 slw(u32 value, u64 shift)
	{
		shift &= 63;
		return shift >= 32 ? 0 : value << shift;
	}

	constexpr u32 round_up_pow2_32(u32 x)
	{
		return slw(1, 32 - std::countl_zero(x - 1));
	}

	constexpr u32 round_up_pow2_64(u64 x)
	{
		return slw(1, 64 - std::countl_zero(x - 1));
	}

	constexpr u64 bitmap_size_for(u32 max_node)
	{
		return ((((u64{static_cast<u32>(max_node * 2 + 2)} + 7) >> 3) + 0x7f) & ~u64{0x7f});
	}

	// cellNodeStateTree: complete binary tree (node 1 = root), 2 state bits per node
	struct node_state_tree
	{
		u32 bitmap;
		u32 max_node;

		explicit node_state_tree(const CellSheapHeader& hdr)
			: bitmap(static_cast<u32>(hdr.bitmap))
			, max_node(hdr.max_node)
		{
		}

		be_t<u32>& word(u32 node) const
		{
			return *vm::_ptr<be_t<u32>>(bitmap + ((node >> 4) << 2));
		}

		static u32 shift(u32 node)
		{
			return 30 - ((node & 15) << 1);
		}

		u32 get(u32 node) const
		{
			return (word(node) >> shift(node)) & 3;
		}

		u32 get_or_allocated(u32 node) const
		{
			return node > max_node ? NODE_ALLOCATED : get(node);
		}

		void set(u32 node, u32 state) const
		{
			auto& w = word(node);
			w = (w & ~(3u << shift(node))) | (state << shift(node));
		}

		static bool is_used(u32 state)
		{
			return state == NODE_ALLOCATED || state == NODE_FULL;
		}

		void mark_allocated(u32 node) const
		{
			if (node <= max_node && get(node) != NODE_FREE)
			{
				cellSheap.error("cellNodeStateTree: marking non-free node %u (state=%u)", node, get(node));
			}

			set(node, NODE_ALLOCATED);

			u32 x = node;

			while (x > 1)
			{
				const u32 buddy = (x & 1) ? x - 1 : x + 1;

				if (buddy <= max_node && !is_used(get(buddy)))
				{
					break;
				}

				x >>= 1;
				set(x, NODE_FULL);
			}

			for (u32 p = x >> 1, st = get_or_allocated(p); p && st != NODE_PARTIAL; p >>= 1, st = get_or_allocated(p))
			{
				if (st != NODE_FREE)
				{
					cellSheap.error("cellNodeStateTree: unexpected parent state (node=%u, state=%u)", p, st);
				}

				set(p, NODE_PARTIAL);
			}
		}

		void init(u64 bitmap_size) const
		{
			std::memset(vm::base(bitmap), 0, static_cast<u32>(bitmap_size));

			for (u32 m = max_node;;)
			{
				if (m)
				{
					if (round_up_pow2_32(m) - m == 1)
					{
						return;
					}

					if (m & 1)
					{
						m >>= 1;
						continue;
					}
				}

				mark_allocated(m + 1);

				if (!m)
				{
					return;
				}

				m >>= 1;
			}
		}

		u32 skip_subtree(u32 from, u32 node) const
		{
			u32 x = from;

			while (is_used(get_or_allocated(x >> 1)))
			{
				x >>= 1;
			}

			u32 next = x + 1;

			while (next && next <= node)
			{
				next <<= 1;
			}

			return next;
		}

		u32 allocate(u32 level) const
		{
			const u32 first = slw(1, level);
			const u32 end = std::min<u32>(first * 2 - 1, max_node);

			for (u32 node = first; node && node < end;)
			{
				u32 from = node;

				if (node <= max_node && get(node) == NODE_FREE)
				{
					u32 a = node;
					bool available = false;

					while (true)
					{
						const u32 st = get(a);

						if (st == NODE_FREE)
						{
							a >>= 1;

							if (!a)
							{
								available = true;
								break;
							}

							if (a > max_node)
							{
								break;
							}

							continue;
						}

						if (st == NODE_PARTIAL)
						{
							available = true;
						}
						else if (st == NODE_FULL)
						{
							cellSheap.error("cellNodeStateTree: full ancestor %u above free node %u", a, node);
						}

						break;
					}

					if (available)
					{
						mark_allocated(node);
						return node;
					}

					from = a;
				}

				node = skip_subtree(from, node);
			}

			return 0;
		}

		error_code free(u32 node) const
		{
			if (node > max_node)
			{
				return CELL_SHEAP_ERROR_INVAL;
			}

			u32 st = get(node);

			if (st == NODE_PARTIAL || st == NODE_FULL)
			{
				return CELL_SHEAP_ERROR_FAULT;
			}

			while (st == NODE_FREE)
			{
				node >>= 1;

				if (!node)
				{
					return CELL_SHEAP_ERROR_INVAL;
				}

				if (node > max_node)
				{
					break;
				}

				st = get(node);

				if (st != NODE_FREE && st != NODE_ALLOCATED)
				{
					cellSheap.error("cellNodeStateTreeFree: node %u is not allocated (state=%u)", node, st);
					return CELL_SHEAP_ERROR_INVAL;
				}
			}

			set(node, NODE_FREE);

			for (u32 p = node >> 1; p && p <= max_node && get(p) == NODE_FULL; p >>= 1)
			{
				set(p, NODE_PARTIAL);
			}

			while (node != 1)
			{
				const u32 buddy = (node & 1) ? node - 1 : node + 1;
				node >>= 1;

				if (buddy > max_node || get(buddy) != NODE_FREE || !node)
				{
					break;
				}

				set(node, NODE_FREE);
			}

			return CELL_OK;
		}

		u64 query_max(u64 root_size) const
		{
			if (!max_node)
			{
				return 0;
			}

			u32 node = 1;

			while (get(node) != NODE_FREE)
			{
				if (++node > max_node)
				{
					return 0;
				}
			}

			return root_size >> (31 - std::countl_zero(node));
		}

		u64 query_free(u64 size) const
		{
			u64 total = 0;

			for (u32 node = 1; node <= max_node;)
			{
				u32 st = get(node);

				while (st == NODE_PARTIAL)
				{
					node <<= 1;
					size >>= 1;

					if (node > max_node)
					{
						return total;
					}

					st = get(node);
				}

				if (st == NODE_FREE)
				{
					total += size;
				}

				while (node & 1)
				{
					node >>= 1;
					size <<= 1;
				}

				if (node <= 1)
				{
					break;
				}

				node++;
			}

			return total;
		}
	};

	bool sheap_lock(ppu_thread& ppu, CellSheapHeader& hdr)
	{
		while (!hdr.lock.compare_and_swap_test(0, 1))
		{
			if (ppu.test_stopped())
			{
				return false;
			}
		}

		return true;
	}

	void sheap_unlock(CellSheapHeader& hdr)
	{
		hdr.lock.release(0);
	}

	error_code sheap_initialize(u32 sheap, u32 bitmap, u64 size, u32 tag)
	{
		auto& hdr = *vm::_ptr<CellSheapHeader>(sheap);

		hdr.self = sheap;
		hdr.lock.release(0);
		hdr.tag2 = tag;
		hdr.tag = tag;

		const u64 blocks = size >> 7;

		if (!blocks)
		{
			cellSheap.error("_cellSheapInitialize: area too small (size=0x%llx)", size);
			return CELL_SHEAP_ERROR_INVAL;
		}

		const u64 bitmap_nodes = blocks + round_up_pow2_64(blocks) - 1;

		if (bitmap_nodes > u32{umax})
		{
			return CELL_SHEAP_ERROR_INVAL;
		}

		const u64 bitmap_size = bitmap_size_for(static_cast<u32>(bitmap_nodes));
		const u64 buffer_size = size - bitmap_size;
		hdr.buffer_size = buffer_size;

		const u64 leaves = buffer_size >> 7;

		if (leaves < 2)
		{
			cellSheap.error("_cellSheapInitialize: area too small (size=0x%llx, buffer_size=0x%llx)", size, buffer_size);
			return CELL_SHEAP_ERROR_INVAL;
		}

		const u32 max_node = static_cast<u32>(round_up_pow2_64(leaves) + leaves - 1);

		hdr.bitmap = bitmap;
		hdr.bitmap_size = bitmap_size;
		hdr.max_node = max_node;
		node_state_tree(hdr).init(bitmap_size);

		hdr.base = static_cast<u32>(bitmap + bitmap_size);
		hdr.root_size = buffer_size ? round_up_pow2_64(buffer_size) : 0;

		atomic_fence_seq_cst();
		return CELL_OK;
	}

	u32 sheap_allocate(ppu_thread& ppu, u32 sheap, u64 size)
	{
		if (!size)
		{
			size = 1;
		}

		if (sheap % 128)
		{
			return 0;
		}

		auto& hdr = *vm::_ptr<CellSheapHeader>(sheap);

		if (!sheap_lock(ppu, hdr))
		{
			return 0;
		}

		u32 result = 0;
		const u64 root_size = hdr.root_size;

		if (size <= root_size)
		{
			const s32 level = std::countl_zero(std::max<u64>(size, 0x80) - 1) - std::countl_zero(root_size - 1);

			if (level >= 0 && level < 32)
			{
				if (const u32 node = node_state_tree(hdr).allocate(level))
				{
					const u32 depth = 31 - std::countl_zero(node);
					result = static_cast<u32>((node - (1u << depth)) * static_cast<u32>(root_size >> depth) + hdr.base);
				}
			}
		}

		sheap_unlock(hdr);
		return result;
	}

	error_code sheap_free(ppu_thread& ppu, u32 sheap, u32 ptr)
	{
		if (sheap % 128)
		{
			return CELL_SHEAP_ERROR_ALIGN;
		}

		auto& hdr = *vm::_ptr<CellSheapHeader>(sheap);

		if (!sheap_lock(ppu, hdr))
		{
			return CELL_OK;
		}

		error_code result = CELL_SHEAP_ERROR_INVAL;
		const s32 offset = static_cast<s32>(ptr - hdr.base);

		if (offset >= 0 && offset % 128 == 0)
		{
			const u32 node = static_cast<u32>((static_cast<u64>(offset) >> 7) + (hdr.root_size >> 7));

			if (node)
			{
				result = node_state_tree(hdr).free(node);
			}
		}

		sheap_unlock(hdr);
		return result;
	}

	auto& key_entry(u32 table, CellSheapKey key)
	{
		return *vm::_ptr<atomic_be_t<u64>>(table + key * 8);
	}

	// Adds a reference to the object linked to key; out_ea = 0 means the caller must create it
	error_code key_acquire(ppu_thread& ppu, u32 keysheap, CellSheapKey key, u32& out_ea)
	{
		if (keysheap % 128)
		{
			return CELL_SHEAP_ERROR_ALIGN;
		}

		if (key >= key_count)
		{
			return CELL_SHEAP_ERROR_INVAL;
		}

		auto& hdr = *vm::_ptr<CellSheapHeader>(keysheap);
		auto& entry = key_entry(static_cast<u32>(hdr.key_table), key);

		u32 nval = 0;

		while (true)
		{
			u64 old = entry.load();
			const u32 refs = static_cast<u32>(old >> 32);
			nval = static_cast<u32>(old);

			if ((refs == 0) == (nval == 0) && entry.compare_and_swap_test(old, (u64{refs + 1} << 32) | nval))
			{
				break;
			}

			if (ppu.test_stopped())
			{
				return CELL_OK;
			}
		}

		out_ea = nval ? static_cast<u32>(((nval - 1) << 7) + hdr.base) : 0;
		return CELL_OK;
	}

	// Drops a reference; out_ea != 0 means the last reference was dropped and the object must be freed
	error_code key_release(ppu_thread& ppu, u32 keysheap, CellSheapKey key, u32& out_ea)
	{
		if (keysheap % 128 || key >= key_count)
		{
			return CELL_SHEAP_ERROR_INVAL;
		}

		auto& hdr = *vm::_ptr<CellSheapHeader>(keysheap);
		auto& entry = key_entry(static_cast<u32>(hdr.key_table), key);

		u32 refs = 0;
		u32 nval = 0;

		while (true)
		{
			u64 old = entry.load();
			refs = static_cast<u32>(old >> 32);
			nval = static_cast<u32>(old);

			if (!refs)
			{
				return CELL_SHEAP_ERROR_BUSY;
			}

			if (nval && entry.compare_and_swap_test(old, (u64{refs - 1} << 32) | nval))
			{
				break;
			}

			if (ppu.test_stopped())
			{
				return CELL_OK;
			}
		}

		out_ea = refs == 1 ? static_cast<u32>(((nval - 1) << 7) + hdr.base) : 0;
		return CELL_OK;
	}

	// Publishes the created object (ea != 0) or aborts creation (ea == 0)
	error_code key_publish(u32 keysheap, CellSheapKey key, u32 ea)
	{
		if (keysheap % 128)
		{
			return CELL_SHEAP_ERROR_ALIGN;
		}

		if (key >= key_count)
		{
			return CELL_SHEAP_ERROR_INVAL;
		}

		auto& hdr = *vm::_ptr<CellSheapHeader>(keysheap);
		auto& entry = key_entry(static_cast<u32>(hdr.key_table), key);

		const u64 old = entry.load();

		if (!(old >> 32) || static_cast<u32>(old))
		{
			return CELL_SHEAP_ERROR_BUSY;
		}

		if (!ea)
		{
			entry.compare_and_swap(old, old & 0xffffffff);
			return CELL_OK;
		}

		const u64 base = hdr.base;

		if (ea % 128 || ea < base || ea >= base + hdr.buffer_size)
		{
			return CELL_SHEAP_ERROR_INVAL;
		}

		const u64 nval = ((ea - base) >> 7) + 1;

		entry.atomic_op([&](be_t<u64>& v)
		{
			v = (v & ~u64{0xffffffff}) | static_cast<u32>(nval);
		});

		return CELL_OK;
	}

	// Unlinks the key after the last reference was dropped and the object was freed
	error_code key_unlink(u32 keysheap, CellSheapKey key)
	{
		if (keysheap % 128 || key >= key_count)
		{
			return CELL_SHEAP_ERROR_INVAL;
		}

		auto& hdr = *vm::_ptr<CellSheapHeader>(keysheap);
		auto& entry = key_entry(static_cast<u32>(hdr.key_table), key);

		const u64 old = entry.load();

		if ((old >> 32) || !static_cast<u32>(old) || !entry.compare_and_swap_test(old, 0))
		{
			return CELL_SHEAP_ERROR_BUSY;
		}

		return CELL_OK;
	}

	template <typename Init>
	error_code key_sheap_object_new(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj, u32 keysheap, CellSheapKey key, u64 alloc_size, Init&& init)
	{
		if (!obj || !keysheap || key >= key_count)
		{
			return CELL_SHEAP_ERROR_INVAL;
		}

		u32 ea = 0;

		if (error_code err = key_acquire(ppu, keysheap, key, ea))
		{
			return err;
		}

		if (!ea)
		{
			ea = sheap_allocate(ppu, keysheap, alloc_size);

			if (!ea)
			{
				key_publish(keysheap, key, 0);
				return CELL_SHEAP_ERROR_SHORTAGE;
			}

			if (error_code err = init(ea))
			{
				key_publish(keysheap, key, 0);
				sheap_free(ppu, keysheap, ea);
				return err;
			}

			if (error_code err = key_publish(keysheap, key, ea))
			{
				return err;
			}
		}

		obj->keysheap = keysheap;
		obj->ea = ea;
		obj->key = key;
		atomic_fence_seq_cst();

		return CELL_OK;
	}

	void key_sheap_object_delete(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj, std::string_view func)
	{
		const u32 keysheap = static_cast<u32>(obj->keysheap);
		const CellSheapKey key = obj->key;

		u32 ea = 0;

		if (error_code err = key_release(ppu, keysheap, key, ea))
		{
			cellSheap.error("%s(): failed to release key %u (0x%x)", func, key, +err);
		}

		if (!ea)
		{
			return;
		}

		if (error_code err = sheap_free(ppu, keysheap, ea))
		{
			cellSheap.error("%s(): failed to free object 0x%x (0x%x)", func, ea, +err);
		}

		if (error_code err = key_unlink(keysheap, key))
		{
			cellSheap.error("%s(): failed to unlink key %u (0x%x)", func, key, +err);
		}
	}
}

error_code cellSheapInitialize(vm::ptr<void> sheap, u64 size, u32 tag)
{
	cellSheap.warning("cellSheapInitialize(sheap=*0x%x, size=0x%llx, tag=%d)", sheap, size, tag);

	if (!sheap)
	{
		return CELL_SHEAP_ERROR_INVAL;
	}

	if (sheap.addr() % 128)
	{
		return CELL_SHEAP_ERROR_ALIGN;
	}

	if (size < 0x800 || size > 0x8000000000 || tag > 31)
	{
		return CELL_SHEAP_ERROR_INVAL;
	}

	return sheap_initialize(sheap.addr(), sheap.addr() + sheap_header_size, (size - sheap_header_size) & ~u64{0x7f}, tag);
}

vm::ptr<void> cellSheapAllocate(ppu_thread& ppu, vm::ptr<void> sheap, u64 size)
{
	cellSheap.trace("cellSheapAllocate(sheap=*0x%x, size=0x%llx)", sheap, size);

	return vm::cast(sheap_allocate(ppu, sheap.addr(), size));
}

error_code cellSheapFree(ppu_thread& ppu, vm::ptr<void> sheap, vm::ptr<void> ptr)
{
	cellSheap.trace("cellSheapFree(sheap=*0x%x, ptr=*0x%x)", sheap, ptr);

	return sheap_free(ppu, sheap.addr(), ptr.addr());
}

s32 cellSheapQueryMax(ppu_thread& ppu, vm::ptr<void> sheap)
{
	cellSheap.trace("cellSheapQueryMax(sheap=*0x%x)", sheap);

	if (sheap.addr() % 128)
	{
		return CELL_SHEAP_ERROR_ALIGN;
	}

	auto& hdr = *vm::_ptr<CellSheapHeader>(sheap.addr());

	if (!sheap_lock(ppu, hdr))
	{
		return 0;
	}

	const u64 result = node_state_tree(hdr).query_max(hdr.root_size);
	sheap_unlock(hdr);

	return static_cast<s32>(result);
}

s32 cellSheapQueryFree(ppu_thread& ppu, vm::ptr<void> sheap)
{
	cellSheap.trace("cellSheapQueryFree(sheap=*0x%x)", sheap);

	if (sheap.addr() % 128)
	{
		return CELL_SHEAP_ERROR_ALIGN;
	}

	auto& hdr = *vm::_ptr<CellSheapHeader>(sheap.addr());

	if (!sheap_lock(ppu, hdr))
	{
		return 0;
	}

	const u64 result = node_state_tree(hdr).query_free(hdr.root_size);
	sheap_unlock(hdr);

	return static_cast<s32>(result);
}

error_code cellKeySheapInitialize(vm::ptr<void> keysheap, u64 size, u32 tag)
{
	cellSheap.warning("cellKeySheapInitialize(keysheap=*0x%x, size=0x%llx, tag=%d)", keysheap, size, tag);

	if (!keysheap)
	{
		return CELL_SHEAP_ERROR_INVAL;
	}

	if (keysheap.addr() % 128)
	{
		return CELL_SHEAP_ERROR_ALIGN;
	}

	if (size < 0x800 || size > 0x8000000000 || tag > 31)
	{
		return CELL_SHEAP_ERROR_INVAL;
	}

	auto& hdr = *vm::_ptr<CellSheapHeader>(keysheap.addr());
	const u32 table = keysheap.addr() + sheap_header_size;

	hdr.key_table_size = key_table_size;
	hdr.key_table = table;
	std::memset(vm::base(table), 0, key_table_size);

	return sheap_initialize(keysheap.addr(), table + key_table_size, (size - sheap_header_size - key_table_size) & ~u64{0x7f}, tag);
}

error_code cellKeySheapBufferNew(ppu_thread& ppu, vm::ptr<CellKeySheapBuffer> obj, vm::ptr<void> keysheap, CellSheapKey key, u64 size)
{
	cellSheap.warning("cellKeySheapBufferNew(obj=*0x%x, keysheap=*0x%x, key=%d, size=0x%llx)", obj, keysheap, key, size);

	if (keysheap.addr() % 128)
	{
		return CELL_SHEAP_ERROR_ALIGN;
	}

	if (!obj || !keysheap || key >= key_count)
	{
		return CELL_SHEAP_ERROR_INVAL;
	}

	if (error_code err = key_sheap_object_new(ppu, vm::unsafe_ptr_cast<CellKeySheapObject>(obj), keysheap.addr(), key, size, [](u32) { return error_code{CELL_OK}; }))
	{
		return err;
	}

	obj->size = size;
	return CELL_OK;
}

void cellKeySheapBufferDelete(ppu_thread& ppu, vm::ptr<CellKeySheapBuffer> obj)
{
	cellSheap.warning("cellKeySheapBufferDelete(obj=*0x%x)", obj);

	key_sheap_object_delete(ppu, vm::unsafe_ptr_cast<CellKeySheapObject>(obj), "cellKeySheapBufferDelete");
}

error_code cellKeySheapMutexNew(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj, vm::ptr<void> keysheap, CellSheapKey key)
{
	cellSheap.warning("cellKeySheapMutexNew(obj=*0x%x, keysheap=*0x%x, key=%d)", obj, keysheap, key);

	return key_sheap_object_new(ppu, obj, keysheap.addr(), key, 4, [](u32 ea)
	{
		if (error_code err = cellSyncMutexInitialize(vm::cast(ea)))
		{
			cellSheap.error("cellKeySheapMutexNew(): cellSyncMutexInitialize() failed (0x%x)", +err);
		}

		return error_code{CELL_OK};
	});
}

void cellKeySheapMutexDelete(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj)
{
	cellSheap.warning("cellKeySheapMutexDelete(obj=*0x%x)", obj);

	key_sheap_object_delete(ppu, obj, "cellKeySheapMutexDelete");
}

error_code cellKeySheapBarrierNew(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj, vm::ptr<void> keysheap, CellSheapKey key, u16 total_count)
{
	cellSheap.warning("cellKeySheapBarrierNew(obj=*0x%x, keysheap=*0x%x, key=%d, total_count=%d)", obj, keysheap, key, total_count);

	return key_sheap_object_new(ppu, obj, keysheap.addr(), key, 4, [&](u32 ea)
	{
		return cellSyncBarrierInitialize(vm::cast(ea), total_count);
	});
}

void cellKeySheapBarrierDelete(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj)
{
	cellSheap.warning("cellKeySheapBarrierDelete(obj=*0x%x)", obj);

	key_sheap_object_delete(ppu, obj, "cellKeySheapBarrierDelete");
}

error_code cellKeySheapSemaphoreNew(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj, vm::ptr<void> keysheap, CellSheapKey key, s32 count)
{
	cellSheap.warning("cellKeySheapSemaphoreNew(obj=*0x%x, keysheap=*0x%x, key=%d, count=%d)", obj, keysheap, key, count);

	return key_sheap_object_new(ppu, obj, keysheap.addr(), key, 4, [&](u32 ea)
	{
		vm::_ptr<atomic_be_t<s32>>(ea)->exchange(count);
		return error_code{CELL_OK};
	});
}

void cellKeySheapSemaphoreDelete(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj)
{
	cellSheap.warning("cellKeySheapSemaphoreDelete(obj=*0x%x)", obj);

	key_sheap_object_delete(ppu, obj, "cellKeySheapSemaphoreDelete");
}

error_code cellKeySheapRwmNew(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj, vm::ptr<void> keysheap, CellSheapKey key, u32 size)
{
	cellSheap.warning("cellKeySheapRwmNew(obj=*0x%x, keysheap=*0x%x, key=%d, size=0x%x)", obj, keysheap, key, size);

	return key_sheap_object_new(ppu, obj, keysheap.addr(), key, u64{size} + 0x80, [&](u32 ea)
	{
		return cellSyncRwmInitialize(vm::cast(ea), vm::cast(ea + 0x80), size);
	});
}

void cellKeySheapRwmDelete(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj)
{
	cellSheap.warning("cellKeySheapRwmDelete(obj=*0x%x)", obj);

	key_sheap_object_delete(ppu, obj, "cellKeySheapRwmDelete");
}

error_code cellKeySheapQueueNew(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj, vm::ptr<void> keysheap, CellSheapKey key, u32 size, u32 depth)
{
	cellSheap.warning("cellKeySheapQueueNew(obj=*0x%x, keysheap=*0x%x, key=%d, size=0x%x, depth=0x%x)", obj, keysheap, key, size, depth);

	return key_sheap_object_new(ppu, obj, keysheap.addr(), key, u64{size * depth} + 0x80, [&](u32 ea)
	{
		return cellSyncQueueInitialize(vm::cast(ea), vm::cast(ea + 0x80), size, depth);
	});
}

void cellKeySheapQueueDelete(ppu_thread& ppu, vm::ptr<CellKeySheapObject> obj)
{
	cellSheap.warning("cellKeySheapQueueDelete(obj=*0x%x)", obj);

	key_sheap_object_delete(ppu, obj, "cellKeySheapQueueDelete");
}

DECLARE(ppu_module_manager::cellSheap)("cellSheap", []()
{
	REG_FUNC(cellSheap, cellSheapInitialize);
	REG_FUNC(cellSheap, cellSheapAllocate);
	REG_FUNC(cellSheap, cellSheapFree);
	REG_FUNC(cellSheap, cellSheapQueryMax);
	REG_FUNC(cellSheap, cellSheapQueryFree);

	REG_FUNC(cellSheap, cellKeySheapInitialize);
	REG_FUNC(cellSheap, cellKeySheapBufferNew);
	REG_FUNC(cellSheap, cellKeySheapBufferDelete);

	REG_FUNC(cellSheap, cellKeySheapMutexNew);
	REG_FUNC(cellSheap, cellKeySheapMutexDelete);
	REG_FUNC(cellSheap, cellKeySheapBarrierNew);
	REG_FUNC(cellSheap, cellKeySheapBarrierDelete);
	REG_FUNC(cellSheap, cellKeySheapSemaphoreNew);
	REG_FUNC(cellSheap, cellKeySheapSemaphoreDelete);
	REG_FUNC(cellSheap, cellKeySheapRwmNew);
	REG_FUNC(cellSheap, cellKeySheapRwmDelete);
	REG_FUNC(cellSheap, cellKeySheapQueueNew);
	REG_FUNC(cellSheap, cellKeySheapQueueDelete);
});
