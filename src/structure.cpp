/*
Copyright (c) 2020 Alberto Otero de la Roza <aoterodelaroza@gmail.com>

acpdb is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or (at
your option) any later version.

acpdb is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program.  If not, see <http://www.gnu.org/licenses/>.
*/

#include "structure.h"
#include <iostream>
#include <iomanip>
#include <fstream>
#include <cmath>
#include <algorithm>
#include <unordered_map>
#include <map>
#include <vector>
#include <cstring>
#include <cctype>
#include "parseutils.h"
#include "globals.h"

// Detect the file format from the file (from the number of fields in the third line).
structure::fileformat structure::detectformat(const std::string &filename){
  std::ifstream ifile(filename,std::ios::in);
  if (ifile.fail()) return FORMAT_FAIL;

  std::string line;
  for (int i = 0; i < 3; i++)
    std::getline(ifile,line);
  std::list<std::string> fields = list_all_words(line);

  if (fields.size() == 3)
    return FORMAT_POSCAR;
  else if (fields.size() == 4)
    return FORMAT_XYZ;
  else
    return FORMAT_FAIL;
}

// Detect the file format and read structure from the file. Return non-zero if error; 0 if correct.
int structure::readfile(const std::string &filename){
  fileformat fmt = detectformat(filename);
  if (fmt == FORMAT_XYZ)
    readxyz(filename);
  else if (fmt == FORMAT_POSCAR)
    readposcar(filename);
  else
    return 1;
  return 0;
}

// Read an xyz file. Return non-zero if error; 0 if correct.
int structure::readxyz(const std::string &filename){

  std::string line;
  std::ifstream ifile(filename,std::ios::in);
  if (ifile.fail()) return 1;

  // read xyz header
  ifile >> nat;
  if (ifile.fail()) return 2;
  ifile >> charge >> mult;
  if (ifile.fail()) return 2;

  // discard to the end of the second line
  getline(ifile,line);

  // allocate space for atomic symbols and coordinates
  deallocate();
  allocate();

  // initialize the lattice vectors
  std::fill(r, r+9, 0);

  // read the atomic symbols and coordinates
  for (int i = 0; i < nat; i++){
    std::string atsym;
    ifile >> atsym >> x[3*i+0] >> x[3*i+1] >> x[3*i+2];
    if (ifile.fail()) return 2;

    z[i] = zatguess(atsym);
    if (z[i] == 0) return 3;
  }

  // this is a molecule
  ismol = true;

  // name of the structure
  size_t pos = filename.find_last_of('.');
  if (pos != std::string::npos && filename.substr(pos) == ".xyz")
    name = filename.substr(0,pos);
  else
    name = filename;

  return 0;
}

// Write an xyz file to output stream os. Return non-zero if error; 0 if correct.
int structure::writexyz(std::ostream &os) const {
  if (!x || !z || !ismol) return 1;
  os << nat << std::endl;
  if (os.fail()) return 2;
  return write_coordinate_block(os,true);
}

// Read an POSCAR file. Return non-zero if error; 0 if correct.
int structure::readposcar(const std::string &filename){
  std::ifstream ifile(filename,std::ios::in);
  if (ifile.fail()) return 1;

  // this is a crystal
  ismol = false;
  charge = 0;
  mult = 1;

  // read POSCAR header
  std::string line;
  std::getline(ifile,line);
  if (ifile.fail()) return 2;

  // read the scale factor and the lattice vectors
  double scale, raux[9];
  std::getline(ifile,line);
  if (ifile.fail()) return 2;
  std::list<std::string> sfields = list_all_words(line);
  if (sfields.size() != 1) {
    std::cout << "The POSCAR file must have a single scale factor" << std::endl;
    return 2;
  }
  try {
    scale = std::stod(sfields.front());
  } catch (const std::exception &e) {
    return 2;
  }
  if (scale <= 0.0) {
    std::cout << "The scale factor in the POSCAR file must be positive" << std::endl;
    return 2;
  }

  // read the lattice vectors
  for (int i=0; i<9; i++){
    ifile >> raux[i];
    raux[i] *= scale;
  }
  if (ifile.fail()) return 2;

  // read the atomic symbols
  std::getline(ifile,line); // skip the remainder of the last line
  std::getline(ifile,line);
  std::list<std::string> attyp = list_all_words(line);
  int ntyp = attyp.size();
  if (ifile.fail()) return 2;

  // read the number of atomic types
  std::list<int> nis;
  nat = 0;
  for (int i = 0; i < ntyp; i++){
    int iaux;
    ifile >> iaux;
    nis.push_back(iaux);
    nat += iaux;
  }
  if (ifile.fail()) return 2;

  // read the conversion string
  std::string convstr;
  ifile >> convstr;
  if (ifile.fail()) return 2;
  char cc = std::toupper(convstr[0]);
  bool iscart = (cc == 'C' || cc == 'K');
  if (!iscart && cc != 'D'){
    std::cout << "The conversion string in the POSCAR must be Direct or Cartesian" << std::endl;
    return 2;
  }

  // allocate space for atomic symbols and coordinates
  deallocate();
  allocate();

  // read the atomic coordinates
  auto in = nis.begin();
  auto it = attyp.begin();
  for (int iat = 0; it != attyp.end(); it++, in++){
    for (int i = 0; i < *in; i++, iat++){
      ifile >> x[3*iat+0] >> x[3*iat+1] >> x[3*iat+2];
      z[iat] = zatguess(*it);
      if (z[iat] == 0) return 3;
    }
  }
  if (ifile.fail()) return 2;

  // copy over the lattice vectors
  for (int i=0; i<9; i++)
    r[i] = raux[i];

  // Cartesian coordinates: scale, then convert to fractional, x = c * R^-1
  // (the rows of R are the lattice vectors)
  if (iscart){
    double rinv[9];
    rinv[0] = r[4]*r[8] - r[5]*r[7];
    rinv[1] = r[2]*r[7] - r[1]*r[8];
    rinv[2] = r[1]*r[5] - r[2]*r[4];
    rinv[3] = r[5]*r[6] - r[3]*r[8];
    rinv[4] = r[0]*r[8] - r[2]*r[6];
    rinv[5] = r[2]*r[3] - r[0]*r[5];
    rinv[6] = r[3]*r[7] - r[4]*r[6];
    rinv[7] = r[1]*r[6] - r[0]*r[7];
    rinv[8] = r[0]*r[4] - r[1]*r[3];
    double det = r[0]*rinv[0] + r[1]*rinv[3] + r[2]*rinv[6];
    if (std::abs(det) < 1e-10) {
      std::cout << "The lattice vectors in the POSCAR file are linearly dependent" << std::endl;
      return 2;
    }
    for (int iat = 0; iat < nat; iat++){
      double c[3] = {x[3*iat+0], x[3*iat+1], x[3*iat+2]};
      for (int j = 0; j < 3; j++)
        x[3*iat+j] = scale / det * (c[0] * rinv[0+j] + c[1] * rinv[3+j] + c[2] * rinv[6+j]);
    }
  }

  // name of the structure
  size_t pos = filename.find_last_of("._");
  if (pos != std::string::npos && filename.substr(pos+1) == "POSCAR")
    name = filename.substr(0,pos);
  else
    name = filename;

  return 0;
}

// Write a POSCAR file to output stream os. Return non-zero if error; 0 if correct.
int structure::writeposcar(std::ostream &os) const {
  if (!x || !z || !r || ismol) return 1;

  // write the header
  std::streamsize prec = os.precision(10);
  os << std::fixed;
  os << "crystal" << std::endl;
  os << "1.0" << std::endl;
  for (int i = 0; i < 3; i++)
    os << r[3*i+0] << " " << r[3*i+1] << " " << r[3*i+2] << std::endl;
  if (os.fail()) return 2;

  // build the maps for the atomic orderings
  std::map<unsigned char,int> ntyp;
  std::map<unsigned char,std::list<int>> ityp;
  for (int i = 0; i < nat; i++){
    ntyp[z[i]]++;
    ityp[z[i]].push_back(i);
  }

  // write the atom types and numbers
  for (auto it = ntyp.begin(); it != ntyp.end(); it++)
    os << nameguess(it->first) << (it != ntyp.end()?" ":"");
  os << std::endl;
  for (auto it = ntyp.begin(); it != ntyp.end(); it++)
    os << it->second << (it != ntyp.end()?" ":"");
  os << std::endl;
  os << "Direct" << std::endl;
  if (os.fail()) return 2;

  // write the atomic coordinates
  for (auto it = ityp.begin(); it != ityp.end(); it++)
    for (auto ia = it->second.begin(); ia != it->second.end(); ia++)
      os << x[3*(*ia)+0] << " " << x[3*(*ia)+1] << " " << x[3*(*ia)+2] << std::endl;

  // clean up
  os.precision(prec);
  return 0;
}

// Write a Gaussian input file to output stream os. keyw = method
// keyword. gbs = basis set file. root = root of the file name. a =
// ACP used. Return non-zero if error; 0 if correct.
int structure::writegjf(std::ostream &os, const std::string &keyw, const std::string &gbs, const std::string &root, const acp &a) const{
  if (!ismol || !x || !z) return 1;

  // header
  os << "%chk=" << root << ".chk" << std::endl
     << "%mem=" << 4 << "GB" << std::endl
     << "%nproc=" << 4 << std::endl
     << "#t "
     << keyw << " "
     << (a?"pseudo=read ":"")
     << "Symm=none int=(grid=ultrafine) guess=(read,tcheck) output=wfx" << std::endl
     << std::endl << "title" << std::endl << std::endl;
  if (os.fail()) return 2;

  // coordinate block
  int res = write_coordinate_block(os,true);
  if (res) return res;
  os << std::endl;

  // gen basis set
  if (!gbs.empty())
    os << "@" << gbs << "/N" << std::endl << std::endl;

  // acp
  if (a){
    a.writeacp_gaussian(os);
    os << std::endl;
  }

  // wfx file
  os << root << ".wfx" << std::endl << std::endl;
  if (os.fail()) return 2;

  return 0;
}

// Write a psi4 input file to output stream os. keyw = method
// keyword. root = root of the file name. Return non-zero if error;
// 0 if correct.
int structure::writepsi4(std::ostream &os, const std::string &method, const std::string &basis, const std::string &root) const{
  if (!ismol || !x || !z) return 1;

  // header
  os << "import os" << std::endl
     << "import psi4" << std::endl
     << "import psi4.core" << std::endl << std::endl
     << "memory " << 4 << "GB" << std::endl
     << "set_num_threads(" << 4 << ")" << std::endl << std::endl
     << "molecule mol {" << std::endl;
  if (os.fail()) return 2;

  // coordinate block
  int res = write_coordinate_block(os,true);
  if (res) return res;

  // end of molecule and options
  os << "units angstrom" << std::endl
     << "no_reorient" << std::endl
     << "}" << std::endl << std::endl
     << "psi4_io.set_specific_path(180, './')" << std::endl
     << "psi4_io.set_specific_retention(180, True)" << std::endl
     << "filename = core.get_writer_file_prefix(\"mol\") + '.180.npy'" << std::endl << std::endl
     << "set {" << std::endl
     << "  basis " << basis << std::endl
     << "  scf_type df " << std::endl
     << "  dft_spherical_points 590" << std::endl
     << "  dft_radial_points 99" << std::endl;

  // reference
  if (mult == 1)
    os << "  reference rks" << std::endl;
  else
    os << "  reference uks" << std::endl;
  os << "}" << std::endl << std::endl;

  // energy line and wavefunction file
  os << "E, wfn = energy(\"" << method << "\", return_wfn=True)" << std::endl;
  os << "molden(wfn, \"" << root << ".molden\", dovirtual=False)" << std::endl;
  if (os.fail()) return 2;

  return 0;
}

// Write a Gaussian input file for ACP term evaluation to output
// stream os. keyw = method keyword. gbs = basis set file. root =
// root of the file name. zat,l,exp = term details. Return non-zero
// if error; 0 if correct.
int structure::writegjf_terms(std::ostream &os, const std::string &keyw, const std::string &gbs, const std::string &root,
                              const std::vector<unsigned char> &zat, const std::vector<unsigned char> &lmax, const std::vector<double> &exp) const {
  if (!ismol || !x || !z) return 1;

  // header
  os << "%chk=" << root << ".chk" << std::endl
     << "%mem=" << 4 << "GB" << std::endl
     << "%nproc=" << 4 << std::endl
     << "#t "
     << keyw << " "
     << "Symm=none int=(grid=ultrafine) guess=(read,tcheck)" << std::endl
     << std::endl << "title" << std::endl << std::endl;
  if (os.fail()) return 2;

  // coordinate block
  int res = write_coordinate_block(os,true);
  if (res) return res;
  os << std::endl;

  // gen basis set
  if (!gbs.empty())
    os << "@" << gbs << "/N" << std::endl << std::endl;

  acp::term t;
  t.coef = 0.001;
  for (int iz = 0; iz < zat.size(); iz++){
    t.atom = zat[iz];
    for (unsigned char l = 0; l <= lmax[iz]; l++){
      t.l = l;
      for (int ie = 0; ie < exp.size(); ie++){
        t.exp = exp[ie];

        os << "--Link1--" << std::endl
           << "%chk=" << root << ".chk" << std::endl
           << "%mem=" << 4 << "GB" << std::endl
           << "%nproc=" << 4 << std::endl
           << "#t "
           << keyw << " "
           << "pseudo=read iop(5/13=1,5/36=2,99/5=2) Symm=none geom=check" << std::endl
           << "int=(grid=ultrafine) guess=(read,tcheck) scf=(maxcycle=1)" << std::endl
           << std::endl << "title" << std::endl << std::endl
           << charge << " " << mult << std::endl << std::endl;

        if (!gbs.empty())
          os << "@" << gbs << "/N" << std::endl << std::endl;

        acp a({},t);
        a.writeacp_gaussian(os);
        os << std::endl;
      }
    }
  }
  if (os.fail()) return 2;

  return 0;
}

// Read the structure from a database row obtained via SELECT. Non-zero if error, 0 if correct.
int structure::readdbrow(sqlite3_stmt *stmt){
  if (!stmt) return 1;

  name = std::string((char *) sqlite3_column_text(stmt, 1));
  ismol = sqlite3_column_int(stmt, 2);
  charge = sqlite3_column_int(stmt, 3);
  mult = sqlite3_column_int(stmt, 4);
  nat = sqlite3_column_int(stmt, 5);

  deallocate();
  allocate();

  const double *rptr = (double *) sqlite3_column_blob(stmt, 6);
  if (rptr)
    memcpy(r, rptr, 9 * sizeof(double));
  else
    std::fill(r, r+9, 0);
  memcpy(z, sqlite3_column_blob(stmt, 7), nat * sizeof(unsigned char));
  memcpy(x, sqlite3_column_blob(stmt, 8), 3*nat * sizeof(double));

  return 0;
}

// Write the atomic coordinates block as:
//  symbol x y z
//  ..
// If withcm, precede the block with the charge and multiplicity.
// Return non-zero if error, 0 if correct.
int structure::write_coordinate_block(std::ostream &os, bool withcm/*= false*/) const{
  if (!x || !z) return 1;
  if (withcm)
    os << charge << " " << mult << std::endl;
  std::streamsize prec = os.precision(10);
  os << std::scientific;
  for (int i = 0; i < nat; i++){
    os << std::setw(2) << std::left << nameguess(z[i])
       << std::setw(18) << std::right << x[3*i+0]
       << std::setw(18) << std::right << x[3*i+1]
       << std::setw(18) << std::right << x[3*i+2] << std::endl;
  }
  os.precision(prec);
  os << std::defaultfloat;
  if (os.fail()) return 2;
  return 0;
}
