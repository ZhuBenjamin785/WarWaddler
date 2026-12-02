using System;
using System.IO;
using System.Runtime.InteropServices;
using System.Text;

namespace SignalRoute
{
    // Windows 10 and 11 ship SQLite. Keep connections and statements local to each worker.
    internal sealed class AtlasSqlite : IDisposable
    {
        private IntPtr db;

        internal AtlasSqlite(string path)
        {
            int result = sqlite3_open_v2(Utf8(path), out db, 2 | 4, IntPtr.Zero);
            try
            {
                Check(result);
                Check(sqlite3_busy_timeout(db, 5000));
            }
            catch { Dispose(); throw; }
        }

        internal void Execute(string sql)
        {
            Check(sqlite3_exec(db, Utf8(sql), IntPtr.Zero, IntPtr.Zero, IntPtr.Zero));
        }

        internal Statement Prepare(string sql) { return new Statement(this, sql); }

        private void Check(int result)
        {
            if (result == 0) return;
            IntPtr message = db == IntPtr.Zero ? IntPtr.Zero : sqlite3_errmsg(db);
            throw new IOException("Atlas database (" + result + "): " +
                (message == IntPtr.Zero ? "SQLite error" : ReadUtf8(message)));
        }

        public void Dispose()
        {
            if (db != IntPtr.Zero) sqlite3_close_v2(db);
            db = IntPtr.Zero;
        }

        private static byte[] Utf8(string value) { return Encoding.UTF8.GetBytes(value + "\0"); }

        private static string ReadUtf8(IntPtr pointer)
        {
            if (pointer == IntPtr.Zero) return "";
            int length = 0;
            while (Marshal.ReadByte(pointer, length) != 0) ++length;
            var bytes = new byte[length];
            Marshal.Copy(pointer, bytes, 0, length);
            return Encoding.UTF8.GetString(bytes);
        }

        internal sealed class Statement : IDisposable
        {
            private readonly AtlasSqlite owner;
            private IntPtr handle;

            internal Statement(AtlasSqlite owner, string sql)
            {
                this.owner = owner;
                owner.Check(sqlite3_prepare_v2(owner.db, Utf8(sql), -1, out handle, IntPtr.Zero));
            }

            internal void Set(int index, long value) { owner.Check(sqlite3_bind_int64(handle, index, value)); }
            internal void Set(int index, double value) { owner.Check(sqlite3_bind_double(handle, index, value)); }
            internal void Set(int index, string value)
            {
                owner.Check(sqlite3_bind_text(handle, index, Utf8(value), -1, new IntPtr(-1)));
            }
            internal double Real(int index) { return sqlite3_column_double(handle, index); }
            internal long Number(int index) { return sqlite3_column_int64(handle, index); }
            internal string Text(int index) { return ReadUtf8(sqlite3_column_text(handle, index)); }

            internal bool Read()
            {
                int result = sqlite3_step(handle);
                if (result == 100) return true;
                if (result == 101) return false;
                owner.Check(result);
                return false;
            }

            internal void Reset()
            {
                owner.Check(sqlite3_reset(handle));
                owner.Check(sqlite3_clear_bindings(handle));
            }

            internal void Run()
            {
                Read();
                Reset();
            }

            public void Dispose()
            {
                if (handle != IntPtr.Zero) sqlite3_finalize(handle);
                handle = IntPtr.Zero;
            }
        }

        private const string Dll = "winsqlite3.dll";
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_open_v2(byte[] path, out IntPtr db, int flags, IntPtr vfs);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_close_v2(IntPtr db);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_busy_timeout(IntPtr db, int timeout);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern IntPtr sqlite3_errmsg(IntPtr db);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_exec(IntPtr db, byte[] sql, IntPtr callback, IntPtr param, IntPtr error);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_prepare_v2(IntPtr db, byte[] sql, int size, out IntPtr statement, IntPtr tail);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_finalize(IntPtr handle);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_reset(IntPtr handle);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_clear_bindings(IntPtr handle);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_bind_int64(IntPtr handle, int index, long value);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_bind_double(IntPtr handle, int index, double value);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern double sqlite3_column_double(IntPtr handle, int index);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_bind_text(IntPtr handle, int index, byte[] value, int length, IntPtr destructor);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern long sqlite3_column_int64(IntPtr handle, int index);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern IntPtr sqlite3_column_text(IntPtr handle, int index);
        [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
        private static extern int sqlite3_step(IntPtr handle);
    }
}

