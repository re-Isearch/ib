/* Thin executable wrapper: the implementation lives in ibApps. */
extern int _Ihix_main(int argc, char **argv);

int main(int argc, char **argv)
{
    return _Ihix_main(argc, argv);
}
