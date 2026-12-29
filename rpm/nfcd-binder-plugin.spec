Name: nfcd-binder-plugin

Version: 1.2.3
Release: 0
Summary: Binder-based NCI I/O plugin for nfcd
License: BSD
URL: https://github.com/mer-hybris/nfcd-binder-plugin
Source: %{name}-%{version}.tar.bz2

%define glib_version 2.32
%define libgbinder_version 1.1.57
%define libglibutil_version 1.0.49
%define libncicore_version 1.2.0
%define libnciplugin_version 1.2.4
%define nfcd_version 1.2.12

BuildRequires: pkgconfig
BuildRequires: pkgconfig(glib-2.0) >= %{glib_version}
BuildRequires: pkgconfig(libgbinder) >= %{libgbinder_version}
BuildRequires: pkgconfig(libglibutil) >= %{libglibutil_version}
BuildRequires: pkgconfig(libncicore) >= %{libncicore_version}
BuildRequires: pkgconfig(libnciplugin) >= %{libnciplugin_version}
BuildRequires: pkgconfig(nfcd-plugin) >= %{nfcd_version}

# license macro requires rpm >= 4.11
BuildRequires: pkgconfig(rpm)
%define license_support %(pkg-config --exists 'rpm >= 4.11'; echo $?)

# make_build macro appeared in rpm 4.12
%{!?make_build:%define make_build make %{_smp_mflags}}

Requires: glib2 >= %{glib_version}
Requires: libgbinder >= %{libgbinder_version}
Requires: libglibutil >= %{libglibutil_version}
Requires: libncicore >= %{libncicore_version}
Requires: libnciplugin >= %{libnciplugin_version}
Requires: nfcd >= %{nfcd_version}

%define plugin_dir %{_libdir}/nfcd/plugins

%description
Binder-based NCI I/O plugin for nfcd

%prep
%setup -q

%build
%make_build %{?disable_hexdump: DISABLE_HEXDUMP=1} KEEP_SYMBOLS=1 release

%install
make DESTDIR=%{buildroot} PLUGIN_DIR=%{plugin_dir} install

%check
make -C unit test

%post
systemctl reload-or-try-restart nfcd.service ||:

%postun
systemctl reload-or-try-restart nfcd.service ||:

%files
%dir %{plugin_dir}
%{plugin_dir}/*.so
%if %{license_support} == 0
%license LICENSE
%endif
