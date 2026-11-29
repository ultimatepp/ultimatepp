#include "Core.h"

String VcpkgExe()
{
#ifdef PLATFORM_WIN32
	return GetExeFolder() + "/bin/vcpkg/vcpkg.exe";
#else
	return GetHomeDirFile("vcpkg/vcpkg");
#endif
}

bool IsVcpkgInstalled()
{
	return FileExists(VcpkgExe());
}

bool InstallVcpkg(Function<int(const String&, const String& chdir)> sys)
{
#ifdef PLATFORM_WIN32
	String exedir = GetFileDirectory(VcpkgExe());
	return sys("git clone https://github.com/microsoft/vcpkg.git", exedir) == 0 &&
	       sys("cmd /c \"" + exedir + "/vcpkg/bootstrap-vcpkg.bat\"", Null) == 0;
#else
	String homedir = GetHomeDirectory();
	return sys("git clone https://github.com/microsoft/vcpkg.git", homedir) == 0 &&
	       sys("/bin/sh -e \"" + homedir + "/vcpkg/bootstrap-vcpkg.sh\"", Null) == 0;
#endif
}

bool no_vcpkg_install;

bool IsVcpkgAvailable(Function<int(const String&, const String& chdir)> sys)
{
	if(!IsVcpkgInstalled() && !no_vcpkg_install)
		InstallVcpkg(sys);
	return IsVcpkgInstalled();
}

Vector<VcpkgPackageInfo> VcpkgListInstalled()
{
	VectorMap<String, VcpkgPackageInfo> ms;
	for(Value l : ParseJSON(Sys(VcpkgExe() + " list --x-json"))) {
		String name = ~l["package_name"];
		VcpkgPackageInfo& m = ms.GetAdd(name);
		m.name = name;
		m.triplets.FindAdd(~l["triplet"]);
		m.version = ~l["version"];
		String p = ~l["port_version"];
		if(p != "0")
			m.version << '#' << p;
		if(l["desc"].GetCount())
			m.desc = l["desc"][0];
	}
	return ms.PickValues();
}

Vector<VcpkgPackageInfo> VcpkgListAll()
{
#ifdef PLATFORM_WIN32
	const static String mingit = GetExeDirFile("bin/mingit/cmd/git.exe");
	const static String git = FileExists(mingit) ? mingit : "git";
#else
	const static String git = "git";
#endif

	struct Cache : Moveable<Cache> {
		String head;
		Vector<VcpkgPackageInfo> list;
		void Serialize(Stream& s) { s % head % list; };
	};

	Cache c;
	String cache = ConfigFile("vcpkg.cache");
	String head = TrimBoth(Sys(git + " -C \"" + GetFileFolder(VcpkgExe()) + "\" rev-parse HEAD"));
	if(head.GetCount() != 40) head.Clear();
	if(!LoadFromFile(c, cache, 20261105) || head.IsEmpty() || head != c.head) {
		c.head = head;
		c.list.Clear();
		for(Value l : ParseJSON(Sys(VcpkgExe() + " search --x-json"))) {
			VcpkgPackageInfo& m = c.list.Add();
			m.name = ~l["package_name"];
			m.version = ~l["version"];
			String p = ~l["port_version"];
			if(p != "0")
				m.version << '#' << p;
			if(l["description"].GetCount())
				m.desc = l["description"][0];
		}
		StoreToFile(c, cache, 20261105);
	}
	return pick(c.list);
}

String VcpkgTriplet(const String& builder, const String& compiler, bool so, bool md)
{
	if(builder == "CLANG"){ // llvm-mingw cross-compilation support for Windows
		if(compiler.Find("i686-w64-mingw32")>=0) return so ? "x86-mingw-dynamic-release" : "x86-mingw-static-release";
		if(compiler.Find("x86_64-w64-mingw32")>=0) return so ? "x64-mingw-dynamic-release" : "x64-mingw-static-release";
		if(compiler.Find("aarch64-w64-mingw32")>=0) return so ? "arm64-mingw-dynamic" : "arm64-mingw-static";
	}
#ifdef PLATFORM_WIN32
	if(builder.StartsWith("MSC"))
		return builder.Find("ARM64") >= 0 ? so ? "arm64-windows" : md ? "arm64-windows-static-md" : "arm64-windows-static-release"
				: builder.Find("64") >= 0 ? so ? "x64-windows-release" : md ? "x64-windows-static-md-release" : "x64-windows-static-release"
				: so ? "x86-windows" : md ? "x86-windows-static-md" : "x86-windows-static";
	return "x64-mingw-static-release";
#else
#ifdef CPU_ARM
	String cpu = "arm64";
#else
	String cpu = "x64";
#endif
	return cpu + (so ? "-linux-dynamic" : "-linux");
#endif
}

String VcpkgTriplet(const VectorMap<String, String>& vars, bool so, bool md)
{
	return VcpkgTriplet(vars.Get("BUILDER", Null), vars.Get("COMPILER", Null), so, md);
}

Vector<String> VcpkgTriplets()
{
	Index<String> ts;
	for(FindFile ff(ConfigFile("*.bm")); ff; ff.Next()) {
		VectorMap<String, String> vars;
		String fn = ConfigFile(ff.GetName());
		if(LoadVarFile(fn, vars)) {
			ts.FindAdd(VcpkgTriplet(vars, false, false));
			ts.FindAdd(VcpkgTriplet(vars, false, true));
			ts.FindAdd(VcpkgTriplet(vars, true, false));
			ts.FindAdd(VcpkgTriplet(vars, true, true));
		}
	}
	
	Vector<String> triplets = ts.PickKeys();
	Sort(triplets);
	return triplets;
}

bool VcpkgHasInstalled(Vector<VcpkgPackageInfo>& items, const String& name, const String& triplet)
{
	for(const VcpkgPackageInfo& m : items)
		if(m.name == name && m.triplets.Find(triplet) >= 0)
			return true;
	return false;
}

bool VcpkgInstall(Function<int(const String&, const String& chdir)> sys, const String& name, const String& triplet)
{
	return sys(VcpkgExe() + " install --recurse " + name + ":" + triplet, Null) == 0;
}

Index<String> VcpkgInstalledExternalDependencies(const String& triplet)
{
	Index<String> r;
	Vector<VcpkgPackageInfo> installed = VcpkgListInstalled();
	for(const VcpkgPackageInfo& m : installed)
		if(m.triplets.Find(triplet) >= 0)
			r.FindAdd(m.name);
	return r;
}

bool VcpkInstallMissingExternalDependencies(Function<int(const String&, const String& chdir)> sys, const String& triplet)
{
	bool ok = true;
	Vector<String> missing = MissingExternalDependencies(triplet);
	if(missing.GetCount()) {
		if(!IsVcpkgInstalled())
			InstallVcpkg(sys);
		for(String name : missing)
			if(!VcpkgInstall(sys, name, triplet))\
				ok = false;
	}
	return ok;
}
